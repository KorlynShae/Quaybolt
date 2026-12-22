#include "Language.h"
#include "GamePatch.h"
#include "Paths.h"
#include "VoicePacks.h"
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUrl>
#include <QVersionNumber>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <patch.h>
#define _CompressPlugin_zstd
#define _CompressPlugin_zlib
#include <decompress_plugin_demo.h>

namespace quaybolt {
namespace {
QString digest(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex());
}

bool matches(QFile& file, const QString& md5, const std::atomic_bool& cancel) {
    if (!file.seek(0)) return false;
    QCryptographicHash hash(QCryptographicHash::Md5);
    while (!file.atEnd()) {
        if (cancel.load()) return false;
        const auto block = file.read(512 * 1024);
        if (block.isEmpty()) return false;
        hash.addData(block);
    }
    return hash.result().toHex() == md5.toLatin1();
}

bool openBundle(QFile& file, const QString& path, bool write) {
    int fd = ::open(QFile::encodeName(path).constData(),
                    (write ? O_CREAT | O_RDWR : O_RDONLY) | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    struct stat st{};
    if (!::fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
        file.open(fd, write ? QIODevice::ReadWrite : QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) return true;
    ::close(fd);
    return false;
}

QString prefix(const QJsonObject& category, const QString& key) {
    QString text = category[key].toObject()["url_prefix"].toString();
    while (text.endsWith('/')) text.chop(1);
    const QUrl url(text);
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() ? text : QString();
}
}

QString patchCache(const QString& game, Region region, const QString& root) {
    return paths::downloadsDir() + "/predownload/" + officialGameId(game, region) + "-" +
           digest(QDir(root).canonicalPath().toUtf8());
}

bool clearPatchCache(const QString& cache) {
    if (cache.isEmpty() || QFileInfo(cache).isSymLink() || !QDir(cache).exists()) return false;
    QLockFile lock(cache + ".lock");
    if (!lock.tryLock()) return false;
    const QDir dir(cache);
    static const QRegularExpression owned("^[0-9a-f]{16}_[0-9a-f]{32}$");
    bool ok = true;
    for (const auto& name : dir.entryList(QDir::Files | QDir::NoSymLinks)) {
        if ((name == "complete" || owned.match(name).hasMatch()) && !QFile::remove(dir.filePath(name)))
            ok = false;
    }
    if (dir.isEmpty()) QDir().rmdir(cache);
    return ok;
}

// 旧安装可能没有 .version。完成记录只提供查询线索，仍需核对官方清单和基线。
QString cachedPatchBase(const QString& cache, const QString& target) {
    QFile file;
    if (target.isEmpty() || QFileInfo(cache).isSymLink() || !openBundle(file, cache + "/complete", false)) return {};
    const auto record = QJsonDocument::fromJson(file.read(4 << 20)).object();
    const auto base = record["base"].toString();
    static const QRegularExpression version("^[0-9]+(?:[.][0-9]+){1,3}$");
    if (record["target"].toString() != target || !version.match(base).hasMatch() ||
        QVersionNumber::fromString(base) >= QVersionNumber::fromString(target)) return {};
    return base;
}

QString branchesUrl(const QString& game, Region region) {
    const bool cn = region == Region::China;
    const QString host = cn ? "https://hyp-api.mihoyo.com" : "https://sg-hyp-api.hoyoverse.com";
    return host + "/hyp/hyp-connect/api/getGameBranches?launcher_id=" +
        (cn ? "jGHBHlcOq1" : "VYTpXlbWo8") + "&game_ids%5B%5D=" + officialGameId(game, region);
}

QJsonObject gameBranches(const QByteArray& response, const QString& officialId) {
    const auto json = QJsonDocument::fromJson(response).object();
    if (json["retcode"].toInt(-1) != 0 || officialId.isEmpty()) return {};
    for (const auto item : json["data"].toObject()["game_branches"].toArray()) {
        const auto obj = item.toObject();
        if (obj["game"].toObject()["id"].toString() == officialId) return obj;
    }
    return {};
}

// 目标留空时查询预下载，正式更新必须精确匹配已发布版本。
PatchBuild queryPatch(const QString& game, Region region, const QString& root, const QString& base,
                      const QString& target, const ProxySetting& proxy, std::atomic_bool& cancel,
                      const QJsonObject& branches) {
    const auto* descriptor = findGame(game);
    if (!descriptor || base.isEmpty() || cancel.load()) return {};
    const bool cn = region == Region::China;
    auto current = branches;
    if (current.isEmpty()) {
        const auto response = httpGet(branchesUrl(game, region), proxy, 12000, &cancel);
        if (!response.ok) return {};
        current = gameBranches(response.body, officialGameId(game, region));
    }
    const auto branch = current[target.isEmpty() ? "pre_download" : "main"].toObject();
    const QString tag = branch["tag"].toString();
    if ((!target.isEmpty() && tag != target) || QVersionNumber::fromString(tag) <= QVersionNumber::fromString(base) ||
        !branch["diff_tags"].toArray().contains(base)) return {};
    QJsonObject params;
    for (const auto key : {"branch", "package_id", "password"}) {
        if (branch[key].toString().isEmpty()) return {};
        params[key] = branch[key];
    }
    if (!target.isEmpty()) params["tag"] = tag;
    const QString api = cn ? "https://downloader-api.mihoyo.com" : "https://sg-downloader-api.hoyoverse.com";
    HttpOptions options;
    options.json = QJsonDocument(params).toJson(QJsonDocument::Compact);
    options.maxBytes = 4 << 20;
    auto result = httpGet(api + "/downloader/sophon_chunk/api/getPatchBuild", proxy, 15000, &cancel, nullptr, options);
    auto json = QJsonDocument::fromJson(result.body).object();
    auto data = json["data"].toObject();
    if (!result.ok || json["retcode"].toInt(-1) || data["tag"].toString() != tag) return {};
    PatchBuild build;
    build.cache = patchCache(game, region, root);
    build.base = base;
    build.target = tag;
    QStringList wanted{"game"};
    for (const auto& voice : detectVoicePacks(*descriptor, region, root)) wanted << voice.id;
    for (auto item : data["manifests"].toArray()) {
        auto entry = item.toObject();
        auto key = entry["matching_field"].toString();
        if (!wanted.contains(key) || !entry["stats"].toObject().contains(base) ||
            prefix(entry, "manifest_download").isEmpty() || prefix(entry, "diff_download").isEmpty()) continue;
        build.categories[key] = entry;
    }
    // 预下载必须覆盖已安装语音。发布后个别语音无差分时，仍可复用本体补丁。
    if (!build.categories.contains("game") || (target.isEmpty() && build.categories.size() != wanted.size()))
        return {};
    QByteArray identity = (base + "/" + tag).toUtf8();
    for (const auto& key : build.categories.keys())
        identity += key.toUtf8() + build.categories[key].toObject()["manifest"].toObject()["checksum"].toString().toUtf8();
    build.identity = digest(identity);
    QFile receipt;
    if (openBundle(receipt, build.cache + "/complete", false)) {
        const auto record = QJsonDocument::fromJson(receipt.read(4 << 20)).object();
        const auto files = record["files"].toObject();
        build.complete = record["identity"].toString() == build.identity && !files.isEmpty();
        for (auto it = files.begin(); build.complete && it != files.end(); ++it) {
            const QFileInfo cached(build.cache + "/" + it.key());
            build.complete = cached.isFile() && !cached.isSymLink() && cached.size() == it.value().toInteger(-1);
        }
    }
    return build;
}

GamePatch::GamePatch(PatchBuild b, ProxySetting proxy, std::atomic_bool& cancel, TransferControl& control)
    : build(std::move(b)), proxy_(proxy), cancel_(cancel), control_(control), lock_(build.cache + ".lock") {}

bool GamePatch::prepare(QString& error, bool readOnly) {
    if (build.cache.isEmpty() || QFileInfo(build.cache).isSymLink() ||
        (!readOnly && (!QDir().mkpath(build.cache) || !lock_.tryLock()))) {
        error = Text::tr("预下载缓存不可用或正在使用");
        return false;
    }
    for (const auto& key : build.categories.keys()) {
        auto category = build.categories[key].toObject();
        auto manifest = category["manifest"].toObject();
        auto size = manifest["uncompressed_size"].toString().toLongLong();
        auto url = prefix(category, "manifest_download") + "/" + manifest["id"].toString();
        HttpOptions options;
        options.maxBytes = 64 << 20;
        auto response = httpGet(url, proxy_, 60000, &cancel_, nullptr, options);
        QByteArray raw;
        if (!response.ok || size <= 0 || size > (256 << 20) || zstdDecompressedSize(response.body) > size ||
            !zstdDecompress(response.body, &raw, &error, size) || raw.size() != size ||
            digest(raw) != manifest["checksum"].toString().toLower() ||
            !loadCategory(raw, prefix(category, "diff_download"))) {
            error = Text::tr("差分清单下载或校验失败：") + key + " " + response.error;
            return false;
        }
    }
    if (bundles.isEmpty()) {
        error = Text::tr("没有适用的差分补丁");
        return false;
    }
    for (auto& bundle : bundles) {
        if (cancel_) return false;
        QFile file;
        if (!openBundle(file, build.cache + "/" + bundle.id, false)) continue;
        if (file.size() < bundle.size || (file.size() == bundle.size && matches(file, bundle.checksum, cancel_)))
            bundle.offset = file.size();
    }
    return !cancel_;
}

bool GamePatch::loadCategory(const QByteArray& raw, const QString& prefix) {
    QVector<PatchSlice> entries;
    if (!parsePatchManifest(raw, build.base, entries)) return false;
    for (const auto& slice : entries) {
        if (slices.contains(slice.path)) return false;
        slices.insert(slice.path, slice);
        auto& bundle = bundles[slice.id];
        if (bundle.size && bundle.size != slice.bundleSize) return false;
        bundle = {slice.id, slice.checksum, prefix, slice.bundleSize};
    }
    return true;
}

bool GamePatch::fetch(Bundle& bundle, const std::function<void(qint64)>& progress) {
    if (bundle.offset == bundle.size) return true;
    QFile file;
    if (!openBundle(file, build.cache + "/" + bundle.id, true) || !file.resize(bundle.offset)) return false;
    for (int attempt = 0; attempt < 2 && !cancel_; ++attempt) {
        while (bundle.offset < bundle.size) {
            if (!control_.receive(0, cancel_)) return false;
            HttpOptions options;
            options.maxBytes = qMin<qint64>(8 << 20, bundle.size - bundle.offset);
            options.range = QByteArray::number(bundle.offset) + "-" +
                            QByteArray::number(bundle.offset + options.maxBytes - 1);
            HttpResult data;
            for (int retry = 0; retry < 3 && !cancel_; ++retry) {
                data = httpGet(bundle.prefix + "/" + bundle.id, proxy_, 60000, &cancel_, &control_, options);
                if (data.ok && data.body.size() == options.maxBytes) break;
            }
            if (!data.ok || data.body.size() != options.maxBytes || !file.seek(bundle.offset) ||
                file.write(data.body) != data.body.size() || !file.flush()) return false;
            bundle.offset += data.body.size();
            progress(data.body.size());
        }
        if (matches(file, bundle.checksum, cancel_)) return true;
        if (cancel_ || !file.resize(0)) return false;
        progress(-bundle.size);
        bundle.offset = 0;
    }
    return false;
}

// 发布成功后仍持有缓存锁。只删除本次确实合成成功的包，避免误删其他版本的预下载。
bool GamePatch::removeConsumed(const QSet<QString>& ids) {
    if (!lock_.isLocked()) return false;
    bool ok = true;
    for (const auto& id : ids) {
        if (!bundles.contains(id) || !QFile::remove(build.cache + "/" + id)) ok = false;
    }
    const QString receipt = build.cache + "/complete";
    QFile file;
    if (!ids.isEmpty() && openBundle(file, receipt, false)) {
        const auto record = QJsonDocument::fromJson(file.read(4 << 20)).object();
        const auto files = record["files"].toObject();
        for (const auto& id : ids) {
            if (files.contains(id)) {
                if (!QFile::remove(receipt)) ok = false;
                break;
            }
        }
    }
    return ok;
}

bool GamePatch::finish() {
    QJsonObject files;
    for (const auto& bundle : std::as_const(bundles)) {
        if (bundle.offset != bundle.size) return false;
        files[bundle.id] = bundle.size;
    }
    const auto data = QJsonDocument(QJsonObject{{"identity", build.identity}, {"files", files},
                                                    {"base", build.base}, {"target", build.target}})
                          .toJson(QJsonDocument::Compact);
    QSaveFile receipt(build.cache + "/complete");
    return receipt.open(QIODevice::WriteOnly) && receipt.write(data) == data.size() && receipt.commit();
}

namespace {
struct PatchStream {
    int fd;
    qint64 offset;
    const std::atomic_bool& cancel;
};
hpatch_BOOL readPatch(const hpatch_TStreamInput* stream, hpatch_StreamPos_t pos,
                      unsigned char* out, unsigned char* end) {
    auto& s = *static_cast<PatchStream*>(stream->streamImport);
    return !s.cancel && pos <= stream->streamSize && size_t(end - out) <= stream->streamSize - pos &&
           ::pread(s.fd, out, end - out, s.offset + pos) == end - out;
}
hpatch_BOOL writePatch(const hpatch_TStreamOutput* stream, hpatch_StreamPos_t pos,
                       const unsigned char* data, const unsigned char* end) {
    auto& s = *static_cast<PatchStream*>(stream->streamImport);
    return !s.cancel && pos <= stream->streamSize && size_t(end - data) <= stream->streamSize - pos &&
           ::pwrite(s.fd, data, end - data, pos) == end - data;
}
}

bool GamePatch::apply(const PatchSlice& slice, const QString& root, int output, QString* reason) {
    auto fail = [&](const QString& message) {
        if (reason) *reason = message;
        return false;
    };
    QFile patch;
    if (!openBundle(patch, build.cache + "/" + slice.id, false) || !patch.seek(slice.offset)) return fail(Text::tr("补丁包无法读取"));
    if (patch.peek(8) != "HDIFF13&") {
        if (slice.size != slice.length) return fail(Text::tr("未识别的差分格式"));
        for (qint64 pos = 0; pos < slice.length;) {
            auto block = patch.read(qMin<qint64>(slice.length - pos, 512 * 1024));
            if (cancel_ || block.isEmpty() || ::pwrite(output, block.data(), block.size(), pos) != block.size()) return false;
            pos += block.size();
        }
        return true;
    }
    QFile original;
    if (!slice.original.isEmpty()) {
        const QString path = root + "/" + slice.original;
        QFileInfo info(path);
        if (path.contains(QChar::Null) || !info.isFile() || info.canonicalFilePath() != path ||
            info.size() != slice.originalSize) return fail(Text::tr("基线文件缺失或大小不符"));
        original.setFileName(path);
        if (!original.open(QIODevice::ReadOnly) || !matches(original, slice.originalHash, cancel_))
            return fail(Text::tr("基线文件读取或校验失败"));
    }
    PatchStream from{original.handle(), 0, cancel_}, diff{patch.handle(), slice.offset, cancel_}, to{output, 0, cancel_};
    hpatch_TStreamInput old{&from, quint64(slice.originalSize), readPatch, nullptr};
    hpatch_TStreamInput delta{&diff, quint64(slice.length), readPatch, nullptr};
    hpatch_TStreamOutput dest{&to, quint64(slice.size), nullptr, writePatch};
    hpatch_compressedDiffInfo info{};
    if (!getCompressedDiffInfo(&info, &delta) || info.oldDataSize != old.streamSize ||
        info.newDataSize != dest.streamSize) return fail(Text::tr("差分头或文件大小不符"));
    hpatch_TDecompress decoder{};
    if (info.compressedCount) {
        if (zstdDecompressPlugin.is_can_open(info.compressType)) decoder = zstdDecompressPlugin;
        else if (zlibDecompressPlugin.is_can_open(info.compressType)) decoder = zlibDecompressPlugin;
        else return fail(Text::tr("不支持的差分压缩格式 ") + QString::fromLatin1(info.compressType));
    }
    if (!patch_decompress(&dest, &old, &delta, info.compressedCount ? &decoder : nullptr))
        return fail(Text::tr("差分解码或写入失败"));
    return true;
}
}
