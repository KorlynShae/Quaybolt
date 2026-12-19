#include "GamePatch.h"
#include "GameDownload.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QTemporaryDir>
#include <QUrl>
#include <cstdio>

using namespace quaybolt;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "failed at line %d: %s\n", __LINE__, #test); return 1; } } while (false)

static QByteArray md5(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex();
}
static QByteArray number(quint64 n) {
    QByteArray data;
    while (n >= 128) {
        data += char(128 | (n & 127));
        n >>= 7;
    }
    return data + char(n);
}
static QByteArray field(int key, const QByteArray& bytes) {
    return number(key * 8 + 2) + number(bytes.size()) + bytes;
}
static QByteArray integer(int key, int n) {
    return number(key * 8) + number(n);
}
static bool write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    qputenv("QUAYBOLT_DATA_HOME", temp.path().toUtf8());
    PatchBuild build;
    build.base = "1.0";
    build.target = "2.0";
    build.identity = QString(32, 'a');
    build.cache = patchCache("genshin", Region::China, temp.path());
    CHECK(build.cache != patchCache("genshin", Region::Global, temp.path()));
    CHECK(QDir().mkpath(build.cache));
    std::atomic_bool cancel{};
    TransferControl control;
    // hdiffz 4.12.0 generated from two synthetic text files.
    const QByteArray old = "abcdef\n", target = "abcXYZdef\n";
    const QByteArray delta = QByteArray::fromHex("4844494646313326000a07000000010000000a000961626358595a6465660a");
    const QByteArray raw = "new file";
    const QByteArray bytes = raw + delta;
    const auto hash = md5(bytes);
    const auto id = "0123456789abcdef_" + hash;
    auto entry = [&](bool diff, int offset) {
        auto info = field(1, id) + field(2, "1.0") + integer(4, bytes.size()) + field(5, hash) +
                    integer(6, offset) + integer(7, diff ? delta.size() : raw.size());
        if (diff) info += field(8, "pkg_version") + integer(9, old.size()) + field(10, md5(old));
        return field(1, field(1, diff ? "pkg_version" : "extra") + integer(2, diff ? target.size() : raw.size()) +
                     field(3, md5(diff ? target : raw)) + field(4, field(1, "1.0") + field(2, info)));
    };
    const auto manifest = entry(true, raw.size()) + entry(false, 0);
    QVector<PatchSlice> parsed;
    CHECK(!parsePatchManifest(entry(true, 100), build.base, parsed));
    CHECK(!parsePatchManifest(manifest.chopped(1), build.base, parsed));
    parsed.clear();
    CHECK(parsePatchManifest(manifest, "0.9", parsed) && parsed.isEmpty());
    const QString source = temp.filePath("pkg_version");
    const QString cacheFile = build.cache + "/" + id;
    CHECK(write(source, old) && write(temp.filePath(id), bytes));
    {
        GamePatch patch(build, {}, cancel, control);
        CHECK(patch.loadCategory(manifest, QUrl::fromLocalFile(temp.path()).toString()));
        CHECK(patch.slices.size() == 2 && patch.bundles.size() == 1);
        QString error;
        CHECK(patch.prepare(error));
        CHECK(!clearPatchCache(build.cache));
        auto& bundle = patch.bundles.first();
        qint64 received = 0;
        auto progress = [&](qint64 n) { received += n; };
        cancel = true;
        CHECK(!patch.fetch(bundle, progress));
        cancel = false;
        CHECK(write(cacheFile, bytes.left(5)));
        bundle.offset = 5;
        CHECK(patch.fetch(bundle, progress) && received == bytes.size() - 5);
        CHECK(patch.finish());
        CHECK(cachedPatchBase(build.cache, "2.0") == "1.0");
        CHECK(cachedPatchBase(build.cache, "3.0").isEmpty());
        QFile staged(temp.filePath("staged"));
        CHECK(staged.open(QIODevice::ReadWrite));
        auto slice = patch.slices.value("pkg_version");
        CHECK(patch.apply(slice, temp.path(), staged.handle()));
        CHECK(staged.seek(0) && staged.readAll() == target);
        QFile original(source);
        CHECK(original.open(QIODevice::ReadOnly) && original.readAll() == old);
        CHECK(staged.resize(0) && patch.apply(patch.slices.value("extra"), temp.path(), staged.handle()));
        CHECK(staged.seek(0) && staged.readAll() == raw);
        // 同一个 HDIFF13 的新数据段分别用 zlib、Zstandard 压缩。
        for (const auto& compressed : {
                QByteArray::fromHex("48444946463133267a6c6962000a07000000010000000a0d09f14b4c4a8e888c4a494de30200"),
                QByteArray::fromHex("48444946463133267a737464000a07000000010000000a170928b52ffd045851000061626358595a6465660a65be6251")}) {
            CHECK(write(cacheFile, raw + compressed));
            auto zipped = slice;
            zipped.length = compressed.size();
            CHECK(staged.resize(0) && patch.apply(zipped, temp.path(), staged.handle()));
            CHECK(staged.seek(0) && staged.readAll() == target);
            CHECK(write(cacheFile, raw + compressed.left(16)));
            CHECK(!patch.apply(zipped, temp.path(), staged.handle()));
        }
        CHECK(write(cacheFile, bytes));
        slice.original = "../pkg_version";
        CHECK(!patch.apply(slice, temp.path(), staged.handle()));
        slice.original = "pkg_version";
        CHECK(write(source, "badold\n") && !patch.apply(slice, temp.path(), staged.handle()));
        CHECK(write(cacheFile, "wrong"));
        bundle.offset = 5;
        CHECK(patch.fetch(bundle, progress));
        QFile repaired(cacheFile);
        CHECK(repaired.open(QIODevice::ReadOnly) && repaired.readAll() == bytes);
        repaired.close();

        // 让基线先失配，验证分块补齐；再用正确旧文件完全离线合成。
        const auto hash = QString::fromLatin1(md5(target));
        SophonAsset asset{"pkg_version", target.size(), hash, 0,
                          {{"chunk", hash, {}, 0, target.size(), target.size()}}};
        auto update = [&] {
            GameDownloader worker("genshin", Region::China, temp.path(), {}, 1, true, false);
            DownloadReport result;
            QObject::connect(&worker, &GameDownloader::finished, [&](const DownloadReport& r) { result = r; });
            worker.runWithManifest({asset}, QUrl::fromLocalFile(temp.path()).toString(), "2.0", &patch);
            return result;
        };
        CHECK(write(temp.filePath("chunk"), target));
        auto fallback = update();
        CHECK(fallback.ok && fallback.patchFallbacks == 1 && fallback.bytesDownloaded == target.size());
        CHECK(QFileInfo::exists(cacheFile) && QFileInfo::exists(build.cache + "/complete"));
        CHECK(write(source, old) && QFile::remove(temp.filePath("chunk")));
        const auto other = build.cache + "/0123456789abcdef_" + QString(32, 'b');
        CHECK(write(other, "keep"));
        auto success = update();
        CHECK(success.ok && success.patchedFiles == 1 && success.cachedBundles == 1);
        CHECK(success.bytesPatched == target.size() && !success.bytesDownloaded && !success.bytesResumed);
        CHECK(!QFileInfo::exists(cacheFile) && QFileInfo::exists(other));
        CHECK(!QFileInfo::exists(build.cache + "/complete"));
        QFile installed(source);
        CHECK(installed.open(QIODevice::ReadOnly) && installed.readAll() == target);
    }
    CHECK(clearPatchCache(build.cache) && QFileInfo::exists(source));
    return 0;
}
