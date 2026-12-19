#include "Language.h"
#include "GamePatch.h"
#include "GameDownload.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStorageInfo>
#include <QSet>
#include <sys/file.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

#include "Http.h"
#include "ChunkIndex.h"
#include "VoicePacks.h"
#include "GameDirectoryLock.h"
#include <QSaveFile>
#include <algorithm>

namespace quaybolt {

namespace {

constexpr char kChinaLauncherId[] = "jGHBHlcOq1";
constexpr char kGlobalLauncherId[] = "VYTpXlbWo8";
constexpr char kChinaHypHost[] = "https://hyp-api.mihoyo.com";
constexpr char kGlobalHypHost[] = "https://sg-hyp-api.hoyoverse.com";
constexpr char kChinaBuildHost[] = "https://api-takumi.mihoyo.com";
constexpr char kGlobalBuildHost[] = "https://sg-public-api.hoyoverse.com";

bool matches(int fd, qint64 offset, qint64 size, const QString& expected, const std::atomic_bool& cancel) {
    QCryptographicHash hash(QCryptographicHash::Md5);
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    while (size > 0) {
        if (cancel.load()) return false;
        const auto n = ::pread(fd, buffer.data(), std::min<qint64>(size, buffer.size()), offset);
        if (n <= 0) return false;
        hash.addData(QByteArrayView(buffer.constData(), n));
        offset += n;
        size -= n;
    }
    return hash.result().toHex() == expected.toLatin1();
}

// 规划时只读打开，不创建目录或断点文件，也不跟随末级符号链接。
void openForPreview(QFile& file, const QString& path, bool part) {
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    struct stat st{};
    if (::fstat(fd, &st) || !S_ISREG(st.st_mode) || (part && st.st_nlink != 1) ||
        !file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) ::close(fd);
}

bool matchesChunk(const QFile& file, const SophonChunk& chunk, const std::atomic_bool& cancel) {
    return file.isOpen() && !chunk.md5Decompressed.isEmpty() &&
           chunk.sizeDecompressed <= file.size() - chunk.offset &&
           matches(file.handle(), chunk.offset, chunk.sizeDecompressed, chunk.md5Decompressed, cancel);
}

bool safeAsset(const QString& root, const SophonAsset& asset) {
    if (asset.size < 0 || asset.path.isEmpty() || asset.path.contains(QChar::Null)) return false;
    QString path = root;
    for (const auto& component : asset.path.split('/')) {
        if (component.isEmpty() || component == "." || component == ".." ||
            component.startsWith(".quaybolt-")) return false;
        path += "/" + component;
        if (QFileInfo(path).isSymLink()) return false;
    }
    if (asset.size == 0) return asset.chunks.isEmpty();
    if (asset.md5.size() != 32 || asset.chunks.isEmpty()) return false;
    qint64 end = 0;
    for (const auto& chunk : asset.chunks) {
        if (chunk.name.isEmpty() || chunk.offset != end || chunk.size <= 0 ||
            chunk.sizeDecompressed <= 0 || chunk.sizeDecompressed > asset.size - end) return false;
        end += chunk.sizeDecompressed;
    }
    return end == asset.size;
}

// 逐层打开目录，写入与替换始终相对于同一个父目录描述符。
struct StagedFile {
    int parent = -1;
    int fd = -1;
    int original = -1;
    qint64 originalSize = 0;
    QByteArray name;
    QByteArray part;

    ~StagedFile() { release(); }
    StagedFile() = default;
    StagedFile(const StagedFile&) = delete;
    StagedFile& operator=(const StagedFile&) = delete;

    void release() {
        if (fd >= 0) ::close(fd);
        if (parent >= 0) ::close(parent);
        if (original >= 0) ::close(original);
        parent = fd = original = -1;
    }

    bool open(const QString& root, const SophonAsset& asset) {
        constexpr int flags = O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
        parent = ::open(QFile::encodeName(root).constData(), flags);
        if (parent < 0) return false;
        auto parts = asset.path.split('/');
        name = QFile::encodeName(parts.takeLast());
        for (const auto& partName : parts) {
            const QByteArray dir = QFile::encodeName(partName);
            if (!::mkdirat(parent, dir.constData(), 0755)) {
                if (::fsync(parent)) return false;
            } else if (errno != EEXIST) return false;
            const int next = ::openat(parent, dir.constData(), flags);
            if (next < 0) return false;
            ::close(parent);
            parent = next;
        }
        struct stat st{};
        if (::fstatat(parent, name.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0) {
            if (!S_ISREG(st.st_mode)) return false;
            // 旧文件只读，和暂存文件共用父目录描述符，所有分块完成后才释放。
            original = ::openat(parent, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
            if (original >= 0) {
                if (::fstat(original, &st) || !S_ISREG(st.st_mode)) return false;
                originalSize = st.st_size;
            }
        } else if (errno != ENOENT) return false;
        part = partNameFor(asset);
        fd = ::openat(parent, part.constData(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
        return fd >= 0 && ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
               ::flock(fd, LOCK_EX | LOCK_NB) == 0;
    }

    static QByteArray partNameFor(const SophonAsset& asset) {
        return ".quaybolt-" + QCryptographicHash::hash(asset.path.toUtf8() + ':' + asset.md5.toUtf8(),
                                                       QCryptographicHash::Sha256).toHex() + ".part";
    }

    bool seal(const SophonAsset& asset, const std::atomic_bool& cancel) {
        if (::ftruncate(fd, asset.size) || ::fsync(fd)) return false;
        if (!asset.md5.isEmpty() && !matches(fd, 0, asset.size, asset.md5, cancel)) return false;
        struct stat st{}, current{};
        if (::fstat(fd, &st) || ::fstatat(parent, part.constData(), &current, AT_SYMLINK_NOFOLLOW) ||
            st.st_ino != current.st_ino || st.st_dev != current.st_dev || st.st_nlink != 1) return false;
        return !cancel.load() && !::fsync(parent);
    }
};

bool writeAll(int fd, QByteArrayView data, qint64 offset) {
    qint64 written = 0;
    while (written < data.size()) {
        const ssize_t step = ::pwrite(fd, data.data() + written, data.size() - written,
                                      static_cast<off_t>(offset + written));
        if (step <= 0) return false;
        written += step;
    }
    return true;
}

enum class Reuse { Miss, Copied, WriteError };

Reuse copyChunk(const StagedFile& file, const SophonChunk& chunk, const std::atomic_bool& cancel,
                int input, qint64 sourceOffset) {
    if (input < 0 || chunk.md5Decompressed.isEmpty() ||
        !matches(input, sourceOffset, chunk.sizeDecompressed, chunk.md5Decompressed, cancel))
        return Reuse::Miss;

    // 校验后再写，避免用已变更的旧块覆盖断点。按固定窗口复制，限制并发时的内存占用。
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    qint64 offset = chunk.offset;
    qint64 left = chunk.sizeDecompressed;
    while (left > 0) {
        if (cancel.load()) return Reuse::Miss;
        const auto n = ::pread(input, buffer.data(), std::min<qint64>(left, buffer.size()), sourceOffset);
        if (n <= 0) return Reuse::Miss;
        if (!writeAll(file.fd, QByteArrayView(buffer.constData(), n), offset)) return Reuse::WriteError;
        sourceOffset += n;
        offset += n;
        left -= n;
    }
    return Reuse::Copied;
}

}  // namespace

GameDownloader::GameDownloader(QString gameId, Region region, QString installDir, ProxySetting proxy,
                               int jobs, bool fullVerify, bool dryRun, QString category, QObject* parent)
    : QObject(parent),
      gameId_(std::move(gameId)),
      region_(region),
      installDir_(std::move(installDir)),
      proxy_(std::move(proxy)),
      jobs_(jobs > 0 ? jobs : 16),
      fullVerify_(fullVerify),
      dryRun_(dryRun),
      category_(std::move(category)) {}

void GameDownloader::confirmPlan() {
    decided_.store(true);
    decided_.notify_all();
}

void GameDownloader::requestCancel() {
    cancel_.store(true);
    transfer_.setPaused(false);
    confirmPlan();  // 唤醒仍在等待界面确认的任务
}

bool GameDownloader::readManifest(QVector<SophonAsset>& assets, QString& version, QString& error,
                                  std::atomic_bool& cancel) {
    if (!fetchManifest(&error, cancel)) return false;
    assets = std::move(assets_);
    version = manifestVersion_;
    return true;
}

bool GameDownloader::fetchManifest(QString* error, std::atomic_bool& cancel) {
    const auto get = [&](const QString& url, int timeout) {
        HttpResult response;
        for (int attempt = 0; attempt < 3 && !cancel.load(); ++attempt) {
            response = httpGet(url, proxy_, timeout, &cancel);
            if (response.ok || (response.status >= 400 && response.status < 500 &&
                                response.status != 408 && response.status != 429)) break;
            if (attempt < 2 && !cancel.load()) {
                emit log(Text::tr("清单请求中断，正在重试…"));
                for (int tick = 0; tick < (10 << attempt) && !cancel.load(); ++tick)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
        return response;
    };
    const bool china = region_ == Region::China;
    const QString officialId = officialGameId(gameId_, region_);
    if (officialId.isEmpty()) {
        *error = Text::tr("未知游戏 ID");
        return false;
    }

    const QString hypHost = china ? kChinaHypHost : kGlobalHypHost;
    const QString launcherId = china ? kChinaLauncherId : kGlobalLauncherId;
    const QString branchesUrl =
        QString("%1/hyp/hyp-connect/api/getGameBranches?launcher_id=%2&game_ids[]=%3")
            .arg(hypHost, launcherId, officialId);
    HttpResult branches = get(branchesUrl, 30000);
    if (!branches.ok) {
        *error = Text::tr("获取分支失败：") + branches.error;
        return false;
    }
    const QJsonObject branchesRoot = QJsonDocument::fromJson(branches.body).object();
    const QJsonArray branchList = branchesRoot.value("data").toObject().value("game_branches").toArray();
    if (branchList.isEmpty()) {
        *error = Text::tr("分支接口没有返回数据");
        return false;
    }
    const QJsonObject main = branchList.first().toObject().value("main").toObject();
    const QString packageId = main.value("package_id").toString();
    const QString password = main.value("password").toString();
    const QString tag = main.value("tag").toString();
    const QString branch = main.value("branch").toString("main");
    if (packageId.isEmpty() || password.isEmpty() || tag.isEmpty()) {
        *error = Text::tr("分支信息不完整");
        return false;
    }
    manifestVersion_ = tag;
    emit log(Text::tr("官方分支：%1，版本 %2，包 %3").arg(branch, tag, packageId));

    const QString buildUrl =
        QString("%1/downloader/sophon_chunk/api/getBuild?branch=%2&password=%3&package_id=%4&tag=%5")
            .arg(china ? kChinaBuildHost : kGlobalBuildHost, branch, password, packageId, tag);
    HttpResult build = get(buildUrl, 30000);
    if (!build.ok) {
        *error = Text::tr("获取构建失败：") + build.error;
        return false;
    }
    const QJsonObject buildRoot = QJsonDocument::fromJson(build.body).object();
    const QJsonArray manifests = buildRoot.value("data").toObject().value("manifests").toArray();
    if (manifests.isEmpty()) {
        *error = Text::tr("构建接口没有返回清单");
        return false;
    }

    QJsonObject chosen;
    QStringList available;
    for (const auto& value : manifests) {
        const QJsonObject manifest = value.toObject();
        available << manifest.value("matching_field").toString();
        if (manifest.value("matching_field").toString() == category_) chosen = manifest;
    }
    if (chosen.isEmpty()) {
        *error = Text::tr("官方清单里没有类别「%1」，可用：%2").arg(category_, available.join("、"));
        return false;
    }
    emit log(Text::tr("清单类别：%1").arg(category_));

    const QJsonObject manifestInfo = chosen.value("manifest").toObject();
    const QJsonObject chunkDownload = chosen.value("chunk_download").toObject();
    const QJsonObject manifestDownload = chosen.value("manifest_download").toObject();
    const QString manifestId = manifestInfo.value("id").toString();
    const QString manifestPrefix = manifestDownload.value("url_prefix").toString();
    chunkPrefix_ = chunkDownload.value("url_prefix").toString();
    const QString suffix = chunkDownload.value("url_suffix").toString();
    if (!suffix.isEmpty()) chunkPrefix_ += suffix;
    if (manifestId.isEmpty() || manifestPrefix.isEmpty() || chunkPrefix_.isEmpty()) {
        *error = Text::tr("清单地址不完整");
        return false;
    }
    manifestSource_ = manifestPrefix + "/" + manifestId;

    emit log(Text::tr("下载清单：") + manifestSource_);
    HttpResult manifest = get(manifestSource_, 120000);
    if (!manifest.ok) {
        *error = Text::tr("下载清单失败：") + manifest.error;
        return false;
    }
    QByteArray raw;
    QString zstdError;
    if (!zstdDecompress(manifest.body, &raw, &zstdError)) {
        *error = Text::tr("清单解压失败：") + zstdError;
        return false;
    }
    QString parseError;
    assets_ = parseSophonManifest(raw, &parseError);
    if (assets_.isEmpty()) {
        *error = Text::tr("清单解析失败：") + parseError;
        return false;
    }
    emit log(Text::tr("清单包含 %1 个条目，压缩大小 %2 MiB")
                 .arg(assets_.size())
                 .arg(manifest.body.size() / (1024 * 1024)));
    return true;
}

bool GameDownloader::isNeeded(const QString& path, const SophonAsset& asset) const {
    const QFileInfo info(path);
    if (!info.isFile() || info.size() != asset.size) return true;
    if (asset.size == 0) return false;
    // 允许调用方关闭整文件哈希（只按大小判断）。
    if (!fullVerify_) return false;
    // 其余情况核对哈希，避免内容损坏被漏掉。
    if (asset.md5.isEmpty()) return false;
    QFile file(path);
    return !file.open(QIODevice::ReadOnly) || !matches(file.handle(), 0, asset.size, asset.md5, cancel_);
}

void GameDownloader::runWithManifest(QVector<SophonAsset> assets, const QString& chunkPrefix,
                                     const QString& version, GamePatch* preparedPatch) {
    assets_ = std::move(assets);
    chunkPrefix_ = chunkPrefix;
    manifestVersion_ = version;
    processManifest(false, preparedPatch);
}

void GameDownloader::run() {
    if (preTarget_.isEmpty()) {
        processManifest(true);
        return;
    }
    DownloadReport report;
    report.dryRun = dryRun_;
    report.version = preTarget_;
    report.ok = predownload(report);
    report.bytesDownloaded = transfer_.received();
    report.notes << Text::tr("预下载实际接收 %1 字节，完成 %2/%3 个补丁包")
                        .arg(report.bytesDownloaded).arg(report.filesDone).arg(report.filesTotal);
    report.canceled = !report.ok && cancel_;
    if (report.canceled) report.error = Text::tr("已取消");
    emit finished(report);
}

bool GameDownloader::predownload(DownloadReport& report) {
    auto build = queryPatch(gameId_, region_, installDir_, baseVersion_, {}, proxy_, cancel_);
    if (build.target != preTarget_) {
        report.error = Text::tr("预下载版本已变化或暂不可用，请重新检查版本");
        return false;
    }
    GamePatch patch(build, proxy_, cancel_, transfer_);
    if (!patch.prepare(report.error, dryRun_)) return false;
    for (const auto& category : build.categories.keys())
        if (category != "game") report.voices << voiceName(category);
    report.filesTotal = patch.bundles.size();
    report.bytesPlanned = 0;
    for (const auto& bundle : std::as_const(patch.bundles)) {
        if (bundle.offset < bundle.size) ++report.filesNeeded;
        report.bytesTotal += bundle.size;
        report.bytesPlanned += bundle.size - bundle.offset;
        report.bytesResumed += bundle.offset;
    }
    report.notes << Text::tr("预下载 %1 → %2，预计下载 %3 字节，已缓存 %4 字节")
        .arg(build.base, build.target).arg(report.bytesPlanned).arg(report.bytesResumed);
    if (!report.voices.isEmpty()) report.notes << Text::tr("预下载语音：") + report.voices.join("、");
    report.spaceNeeded = report.bytesPlanned;
    QStorageInfo storage(build.cache);
    report.spaceAvailable = storage.bytesAvailable();
    if (dryRun_) return true;
    if (report.spaceAvailable >= 0 && report.spaceAvailable < report.spaceNeeded) {
        report.error = Text::tr("预下载缓存空间不足，需要 %1 MiB，可用 %2 MiB")
                           .arg((report.spaceNeeded + 1048575) / 1048576).arg(report.spaceAvailable / 1048576);
        return false;
    }
    if (confirm_) {
        emit planReady(report);
        decided_.wait(false);
    }
    if (cancel_) return false;
    storage.refresh();
    if (storage.isReady() && storage.bytesAvailable() >= 0 && storage.bytesAvailable() < report.spaceNeeded) {
        report.error = Text::tr("预下载缓存空间不足");
        return false;
    }
    QFile::remove(build.cache + "/complete");
    emit log(Text::tr("预下载 %1 → %2，仅写入 %3").arg(build.base, build.target, build.cache));
    qint64 done = report.bytesResumed;
    QElapsedTimer clock;
    clock.start();
    qint64 last = 0;
    for (auto& bundle : patch.bundles) {
        if (cancel_) return false;
        if (!patch.fetch(bundle, [&](qint64 count) {
            done += count;
            emit progress(done, report.bytesTotal, report.filesDone, report.filesTotal, transfer_.received());
            const auto rate = (transfer_.received() - last) * 1000 / qMax<qint64>(1, clock.elapsed());
            emit transferStats(rate, rate ? (report.bytesTotal - done) / rate : -1, transfer_.paused());
            last = transfer_.received();
            clock.restart();
        })) {
            report.error = Text::tr("补丁下载或校验失败，已保留断点：") + bundle.id;
            return false;
        }
        ++report.filesDone;
    }
    if (cancel_ || !patch.finish()) {
        report.error = Text::tr("无法保存预下载记录");
        return false;
    }
    emit progress(done, report.bytesTotal, report.filesDone, report.filesTotal, transfer_.received());
    return true;
}


void GameDownloader::processManifest(bool fetch, GamePatch* patch) {
    DownloadReport report;
    report.dryRun = dryRun_;
    GameDirectoryLock lock;
    const auto mode = dryRun_ ? GameDirectoryLock::Mode::Read : GameDirectoryLock::Mode::Exclusive;
    if (!lock.acquire(installDir_, mode, &report.error)) {
        emit finished(report);
        return;
    }
    const QString root = QDir(installDir_).canonicalPath();
    const GameDescriptor* game = findGame(gameId_);
    if (root.isEmpty() || !game) {
        report.error = Text::tr("无法解析游戏或安装目录");
        emit finished(report);
        return;
    }
    if (category_ != "game" && !game->voices.contains(category_)) {
        report.error = Text::tr("无法识别的语音类别");
        emit finished(report);
        return;
    }
    const QString exe = game->executableFor(region_);
    for (const auto& other : games()) {
        for (const auto& name : {other.chinaExe, other.globalExe}) {
            if (name != exe && QFileInfo(root + "/" + name).isFile()) {
                report.error = Text::tr("安装目录中存在其他游戏或区服的入口：") + name;
                emit finished(report);
                return;
            }
        }
    }
    if (fetch && !fetchManifest(&report.error, cancel_)) {
        report.canceled = cancel_.load();
        if (report.canceled) report.error = Text::tr("已取消");
        emit finished(report);
        return;
    }
    report.version = manifestVersion_;
    if (assets_.isEmpty() || chunkPrefix_.isEmpty()) {
        report.error = Text::tr("缺少文件清单或分块地址");
        emit finished(report);
        return;
    }

    // 本体与已安装语言在同一事务中处理，下载地址仍按各自的构建清单选择。
    const QString scope = officialGameId(gameId_, region_) + "-";
    QVector<QString> categories(assets_.size(), category_);
    QHash<QString, QString> prefixes{{category_, chunkPrefix_}};
    QSet<QString> mainFiles;
    if (category_ == "game") {
        for (const auto& asset : std::as_const(assets_)) mainFiles.insert(asset.path);
        if (fetch) {
            QStringList voices;
            for (const auto& pack : detectVoicePacks(*game, region_, root)) voices << pack.id;
            report.initialVoice = initialVoiceForInstall(*game, region_, root, initialVoice_);
            if (!report.initialVoice.isEmpty() && !voices.contains(report.initialVoice))
                voices << report.initialVoice;
            for (const auto& id : voices) {
                GameDownloader voice(gameId_, region_, root, proxy_, jobs_, true, true, id);
                if (!voice.fetchManifest(&report.error, cancel_) || voice.manifestVersion_ != manifestVersion_) {
                    report.canceled = cancel_.load();
                    if (report.error.isEmpty()) report.error = Text::tr("语音包与本体版本不一致，请稍后重试");
                    emit finished(report);
                    return;
                }
                report.voices << voiceName(id);
                prefixes.insert(id, voice.chunkPrefix_);
                categories += QVector<QString>(voice.assets_.size(), id);
                assets_ += voice.assets_;
            }
        }
    }
    if (!report.voices.isEmpty()) {
        report.notes << Text::tr("同步语音：") + report.voices.join("、");
        emit log(report.notes.last());
    }
    const auto urls = std::move(prefixes);
    const auto groups = std::move(categories);
    ChunkIndex indexCache(root);
    bool limitOk = false;
    const qint64 limitMb = qEnvironmentVariableIntValue("QUAYBOLT_DOWNLOAD_LIMIT_MB", &limitOk);
    const bool managed = fullVerify_ && !manifestVersion_.isEmpty() && !(limitOk && limitMb > 0);

    // 找出需要下载或修复的条目。
    struct Task {
        int asset = 0;
        int chunk = 0;
        ChunkSource source;
    };
    std::vector<Task> tasks;
    std::vector<int> neededAssets;
    struct AssetState {
        StagedFile file;
        int pending = 0;
        bool failed = false;
    };
    std::vector<AssetState> states(assets_.size());

    QSet<QString> seen;
    QElapsedTimer scanTimer;
    scanTimer.start();
    emit scanning(0, assets_.size());
    for (int i = 0; i < assets_.size(); ++i) {
        if (cancel_.load()) {
            report.canceled = true;
            report.error = Text::tr("已取消");
            emit finished(report);
            return;
        }
        if (scanTimer.elapsed() >= 250) {
            emit scanning(i, assets_.size());
            scanTimer.restart();
        }
        const SophonAsset& asset = assets_[i];
        if (!asset.size && asset.chunks.isEmpty() && (asset.path.endsWith('/') || asset.type == 1)) continue;
        if (seen.contains(asset.path) || !safeAsset(root, asset)) {
            report.error = Text::tr("清单条目、分块范围或目标路径异常：") + asset.path;
            ++report.filesFailed;
            emit finished(report);
            return;
        }
        seen.insert(asset.path);
        const QString path = installDir_ + "/" + asset.path;
        const bool changed = isNeeded(path, asset);
        indexCache.add(scope + groups[i], asset, changed, cancel_);
        if (!changed) continue;
        neededAssets.push_back(i);
    }

    emit scanning(assets_.size(), assets_.size());
    if (fetch && category_ == "game" && (!mainFiles.contains(exe) || !mainFiles.contains("pkg_version"))) {
        report.error = Text::tr("官方本体清单缺少所选游戏入口或 pkg_version");
        emit finished(report);
        return;
    }

    if (managed) {
        for (const auto& group : urls.keys())
            indexCache.load(scope + group, seen, cancel_);
        for (const auto& old : std::as_const(indexCache.obsolete)) report.obsolete << old.path;
        if (!report.obsolete.isEmpty())
            report.notes << Text::tr("清理 %1 个已核对旧哈希的废弃文件").arg(report.obsolete.size());
    }
    // 测试限额按压缩大小计算，单个文件超过剩余额度时跳过。
    if (limitOk && limitMb > 0) {
        const qint64 limit = limitMb * 1024 * 1024;
        qint64 bytes = 0;
        std::vector<int> limited;
        for (int index : neededAssets) {
            qint64 assetBytes = 0;
            for (const auto& chunk : assets_[index].chunks) {
                if (chunk.size > limit - bytes - assetBytes) {
                    assetBytes = limit + 1;
                    break;
                }
                assetBytes += chunk.size;
            }
            if (assetBytes > limit - bytes) continue;
            limited.push_back(index);
            bytes += assetBytes;
        }
        neededAssets.swap(limited);
        report.notes << Text::tr("测试限制：只处理 %1 个文件（上限 %2 MiB）").arg(neededAssets.size()).arg(limitMb);
    }

    qint64 totalBytes = 0;
    qint64 fromPart = 0, fromOriginal = 0;
    QHash<int, qint64> missing;
    int planned = 0;
    emit planning(0, neededAssets.size());
    QStorageInfo storage(root);
    const qint64 blockSize = std::max(1, storage.blockSize());
    qint64 spaceNeeded = 0;
    const auto allocated = [](const QString& path) -> qint64 {
        struct stat st{};
        if (::lstat(QFile::encodeName(path).constData(), &st) != 0 ||
            !S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_blocks < 0) return 0;
        return std::min<qint64>(st.st_blocks, INT64_MAX / 512) * 512;
    };
    for (int index : neededAssets) {
        const SophonAsset& asset = assets_[index];
        const QString part = QFileInfo(root + "/" + asset.path).absolutePath() + "/" +
                             QString::fromLatin1(StagedFile::partNameFor(asset));
        // 即便只缺一个分块，也要为完整的新文件预留暂存空间，按文件系统块向上取整。
        const qint64 padding = (blockSize - asset.size % blockSize) % blockSize;
        if (asset.size > INT64_MAX - padding ||
            asset.size + padding > INT64_MAX - spaceNeeded) {
            report.error = Text::tr("清单文件总大小溢出");
            emit finished(report);
            return;
        }
        // 整批发布前保留旧件，不能预支替换后才会释放的空间。
        spaceNeeded += std::max<qint64>(0, asset.size + padding - allocated(part));
        QFile staged, original;
        if (!asset.chunks.isEmpty()) {
            openForPreview(staged, part, true);
            openForPreview(original, root + "/" + asset.path, false);
        }
        if (asset.chunks.isEmpty()) tasks.push_back(Task{index, -1, {}});
        for (int c = 0; c < asset.chunks.size(); ++c) {
            tasks.push_back(Task{index, c, {}});
            if (asset.chunks[c].size > INT64_MAX - totalBytes) {
                report.error = Text::tr("清单分块总大小溢出");
                emit finished(report);
                return;
            }
            const auto& chunk = asset.chunks[c];
            totalBytes += chunk.size;
            if (matchesChunk(staged, chunk, cancel_)) fromPart += chunk.size;
            else if (matchesChunk(original, chunk, cancel_)) fromOriginal += chunk.size;
            else {
                tasks.back().source = indexCache.find(chunk, asset.path, cancel_);
                if (!tasks.back().source.path.isEmpty()) fromOriginal += chunk.size;
                else missing[index] += chunk.size;
            }
            if (cancel_.load()) break;
        }
        if (cancel_.load()) break;
        if (++planned == static_cast<int>(neededAssets.size()) || scanTimer.elapsed() >= 250) {
            emit planning(planned, neededAssets.size());
            scanTimer.restart();
        }
    }
    if (cancel_.load()) {
        report.canceled = true;
        report.error = Text::tr("已取消");
        emit finished(report);
        return;
    }
    // 仅选择比缺失分块更小的补丁包。刚打开页面时，后台版本检查可能尚未返回。
    if (fetch && managed && category_ == "game" && baseVersion_.isEmpty()) {
        baseVersion_ = cachedPatchBase(patchCache(gameId_, region_, root), manifestVersion_);
        QFile marker(root + "/.version");
        if (baseVersion_.isEmpty() && QFileInfo(marker).isFile() && !QFileInfo(marker).isSymLink() && marker.open(QIODevice::ReadOnly))
            baseVersion_ = QString::fromUtf8(marker.read(64)).trimmed();
    }
    std::unique_ptr<GamePatch> fetchedPatch;
    QMap<QString, QList<int>> selected;
    qint64 patchSavings = 0;
    if (managed && fetch && category_ == "game" && !baseVersion_.isEmpty() && baseVersion_ != manifestVersion_ && !cancel_) {
        emit log(Text::tr("检查正式版差分补丁与预下载缓存…"));
        auto build = queryPatch(gameId_, region_, root, baseVersion_, manifestVersion_, proxy_, cancel_);
        if (!build.target.isEmpty()) {
            if (build.categories.size() < urls.size()) emit log(Text::tr("部分语音无匹配差分，使用普通分块补齐"));
            fetchedPatch = std::make_unique<GamePatch>(build, proxy_, cancel_, transfer_);
            QString error;
            if (fetchedPatch->prepare(error, dryRun_)) patch = fetchedPatch.get();
            else emit log(error + Text::tr("，使用分块更新"));
        } else if (!cancel_) {
            emit log(Text::tr("未取得匹配的正式差分清单，保留预下载缓存并使用分块更新"));
        }
    }
    if (patch && patch->build.target == manifestVersion_ && managed && category_ == "game") {
        QHash<QString, qint64> cost;
        for (int index : neededAssets) {
            const auto& asset = assets_[index];
            const auto slice = patch->slices.value(asset.path);
            if (!missing.value(index) || slice.id.isEmpty() || slice.md5 != asset.md5 ||
                slice.size != asset.size) continue;
            selected[slice.id] << index;
            cost[slice.id] += missing[index];
        }
        QStorageInfo cache(patch->build.cache);
        qint64 free = cache.bytesAvailable();
        if (cache.device() == storage.device()) free -= spaceNeeded;
        for (const auto& id : selected.keys()) {
            const auto& bundle = patch->bundles[id];
            const auto bytes = bundle.size - bundle.offset;
            if (bytes >= cost[id] || (bytes && free < bytes)) selected.remove(id);
            else {
                patchSavings += cost[id] - bytes;
                free -= bytes;
                if (cache.device() == storage.device()) spaceNeeded += bytes;
            }
        }
    }
    if (cancel_) {
        report.canceled = true;
        report.error = Text::tr("已取消");
        emit finished(report);
        return;
    }
    int patchTotal = 0;
    qint64 cachedBytes = 0;
    for (auto it = selected.cbegin(); it != selected.cend(); ++it) {
        const auto& bundle = patch->bundles[it.key()];
        patchTotal += it.value().size();
        cachedBytes += bundle.offset;
        if (bundle.offset == bundle.size) ++report.cachedBundles;
    }
    if (!selected.isEmpty()) {
        report.patchNotes << Text::tr("差分包已完整缓存 %1/%2 个，含断点共 %3 MiB")
                            .arg(report.cachedBundles).arg(selected.size()).arg(cachedBytes / 1048576);
        report.patchNotes << Text::tr("复用或下载 %1 个差分包，预计节省 %2 MiB，失败时回退到分块更新")
            .arg(selected.size()).arg(patchSavings / 1048576);
        emit log(report.patchNotes.last());
    } else if (patch && !patch->bundles.isEmpty()) {
        report.patchNotes << Text::tr("未选用差分包，所需文件已可复用、清单不匹配或分块下载成本更低");
    }
    report.notes += report.patchNotes;
    storage.refresh();
    const qint64 available = storage.isReady() && storage.bytesAvailable() >= 0
                                 ? storage.bytesAvailable() : INT64_MAX;
    const int jobs = jobs_;
    report.spaceNeeded = spaceNeeded;
    report.spaceAvailable = available == INT64_MAX ? -1 : available;
    const auto neededMiB = spaceNeeded / 1048576 + (spaceNeeded % 1048576 != 0);
    report.notes << Text::tr("预计峰值新增空间 %1 MiB").arg(neededMiB);
    report.bytesPlanned = totalBytes - fromPart - fromOriginal - patchSavings;
    report.notes << Text::tr("预计下载 %1 字节（%2 MiB），旧文件节省 %3 字节，断点节省 %4 字节")
                        .arg(report.bytesPlanned).arg(report.bytesPlanned / 1048576.0, 0, 'f', 2)
                        .arg(fromOriginal).arg(fromPart);
    if (report.spaceAvailable >= 0)
        report.notes << Text::tr("当前可用 %1 MiB%2").arg(available / 1048576)
                            .arg(available < spaceNeeded ? Text::tr("，空间不足") : "");
    if (!dryRun_ && available < spaceNeeded) {
        report.error = Text::tr("可用空间不足，预计需要 %1 MiB，当前可用 %2 MiB")
                           .arg(neededMiB).arg(available / 1048576);
        emit finished(report);
        return;
    }
    report.filesNeeded = static_cast<int>(neededAssets.size());
    report.filesTotal = assets_.size();
    report.bytesTotal = totalBytes;
    report.notes << Text::tr("清单版本 %1，需要处理 %2 个文件、%3 个分块，压缩大小 %4 GiB")
                        .arg(manifestVersion_)
                        .arg(report.filesNeeded)
                        .arg(tasks.size())
                        .arg(totalBytes / (1024.0 * 1024 * 1024), 0, 'f', 2);

    if (dryRun_) {
        report.ok = true;
        emit finished(report);
        return;
    }

    if (confirm_) {
        // 保持目录锁与本次清单，确认前不打开写句柄。执行时再次校验复用数据。
        emit planReady(report);
        decided_.wait(false);
        if (cancel_.load()) {
            report.canceled = true;
            report.error = Text::tr("已取消");
            emit finished(report);
            return;
        }
        QStorageInfo current(root);
        if (current.isReady() && current.bytesAvailable() >= 0 && current.bytesAvailable() < spaceNeeded) {
            report.error = Text::tr("确认后可用空间不足，请重新规划");
            emit finished(report);
            return;
        }
    }

    // 合成成功的文件按正式清单整文件校验，其余文件由分块任务补齐。
    QSet<int> patched;
    QSet<QString> consumed;
    qint64 processed = 0;
    if (patchTotal) {
        emit patching(0, patchTotal, 0);
        scanTimer.restart();
    }
    for (auto it = selected.cbegin(); it != selected.cend() && !cancel_; ++it) {
        auto& bundle = patch->bundles[it.key()];
        if (!patch->fetch(bundle, [&](qint64) {
            emit patching(patched.size() + report.patchFallbacks, patchTotal, transfer_.received());
        })) {
            if (cancel_) break;
            report.patchFallbacks += it.value().size();
            emit log(Text::tr("差分包 %1 下载或校验失败，%2 个文件改用分块").arg(it.key()).arg(it.value().size()));
            continue;
        }
        bool complete = true;
        for (const auto index : it.value()) {
            if (!transfer_.receive(0, cancel_)) break;
            const auto& asset = assets_[index];
            StagedFile staged;
            QString reason;
            if (!staged.open(root, asset)) reason = Text::tr("无法打开暂存文件");
            else if (!patch->apply(patch->slices.value(asset.path), root, staged.fd, &reason)) {
                if (reason.isEmpty()) reason = Text::tr("补丁读取或写入失败");
            } else if (!staged.seal(asset, cancel_)) reason = Text::tr("合成文件校验失败");
            if (cancel_) break;
            if (reason.isEmpty()) {
                patched.insert(index);
                for (const auto& chunk : asset.chunks) processed += chunk.size;
            } else {
                complete = false;
                ++report.patchFallbacks;
                emit log(Text::tr("差分回退 · %1 · %2").arg(asset.path, reason));
            }
            if (scanTimer.elapsed() > 300) {
                emit patching(patched.size() + report.patchFallbacks, patchTotal, transfer_.received());
                scanTimer.restart();
            }
        }
        if (complete && !cancel_) consumed.insert(it.key());
    }
    report.patchedFiles = patched.size();
    report.bytesPatched = processed;
    if (patchTotal) {
        report.notes << Text::tr("差分合成并校验 %1 个文件（%2 MiB 分块），回退 %3 个文件，补丁实际接收 %4 字节")
                            .arg(patched.size()).arg(processed / 1048576).arg(report.patchFallbacks)
                            .arg(transfer_.received());
        emit patching(patched.size() + report.patchFallbacks, patchTotal, transfer_.received());
        // 已完成整文件 MD5 校验；发布时还会复核。避免再次读写并把合成结果计作断点。
        std::erase_if(tasks, [&](const Task& task) { return patched.contains(task.asset); });
    }
    const auto patchBytes = transfer_.received();
    // 只记录每个文件的分块数；文件描述符在首次写入时按需打开。
    // 全新安装有上万文件，一次性打开会撞上 RLIMIT_NOFILE。
    for (int index : neededAssets) {
        states[index].pending = std::max(1, static_cast<int>(assets_[index].chunks.size()));
    }

    // 并行下载。每个任务独立取回一块、解压、校验、按偏移写入。
    std::atomic<size_t> next{0};
    std::atomic<qint64> downloaded{patchBytes}, reused{0}, resumed{0};
    std::atomic<int> doneFiles{report.patchedFiles};
    std::mutex stateMutex;
    QElapsedTimer timer;
    timer.start();
    qint64 lastEmit = 0;
    std::mutex progressMutex;

    std::atomic_bool offline{false}, diskFull{false};
    std::atomic<qint64> retriedBytes{0};
    std::jthread meter([&](std::stop_token stop) {
        qint64 last = 0, previous = patchBytes;
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const auto now = timer.elapsed();
            if (now - last < 500) continue;
            const qint64 bytes = transfer_.received();
            const qint64 rate = (bytes - previous) * 1000 / (now - last);
            previous = bytes;
            last = now;
            const auto payload = std::max<qint64>(0, bytes - retriedBytes.load());
            const auto remaining = std::max<qint64>(0, report.bytesPlanned - payload);
            emit transferStats(rate, rate ? remaining / rate + (remaining % rate != 0) : -1, transfer_.paused());
        }
    });
    auto worker = [&] {
        for (;;) {
            const size_t index = next.fetch_add(1);
            if (index >= tasks.size() || offline.load() || diskFull.load() || !transfer_.receive(0, cancel_)) break;
            if (cancel_.load()) break;
            const Task task = tasks[index];
            const SophonAsset& asset = assets_.at(task.asset);
            AssetState& state = states[task.asset];
            int fd;
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                if (state.file.fd < 0 && !state.failed && !state.file.open(root, asset)) {
                    if (errno == ENOSPC || errno == EDQUOT) diskFull = true;
                    state.failed = true;
                    state.file.release();
                    if (report.failures.size() < 50) report.failures << Text::tr("无法打开暂存文件：") + asset.path;
                }
                fd = state.file.fd;
            }
            bool fail = fd < 0;
            QString failReason;
            HttpResult result;
            const SophonChunk empty;
            const auto& chunk = task.chunk < 0 ? empty : asset.chunks[task.chunk];
            // 暂存文件可含稀疏区域。只有分块哈希匹配才允许复用。
            const bool staged = task.chunk >= 0 && !fail && !chunk.md5Decompressed.isEmpty() &&
                matches(fd, chunk.offset, chunk.sizeDecompressed, chunk.md5Decompressed, cancel_);
            if (staged) resumed += chunk.size;
            Reuse local = Reuse::Miss;
            if (!fail && !staged && task.chunk >= 0 && !cancel_.load()) {
                if (chunk.sizeDecompressed <= state.file.originalSize - chunk.offset)
                    local = copyChunk(state.file, chunk, cancel_, state.file.original, chunk.offset);
                if (local == Reuse::Miss && !task.source.path.isEmpty()) {
                    QFile source;
                    openForPreview(source, root + "/" + task.source.path, false);
                    local = copyChunk(state.file, chunk, cancel_, source.handle(), task.source.offset);
                }
            }
            if (local == Reuse::Copied) reused += chunk.size;
            if (local == Reuse::WriteError) {
                if (errno == ENOSPC || errno == EDQUOT) diskFull = true;
                fail = true;
                failReason = Text::tr("复用分块写入失败：") + asset.path + " @" + QString::number(chunk.offset);
            }
            if (task.chunk >= 0 && !fail && !staged && local == Reuse::Miss && !cancel_.load()) {
                // 分块失败重试：CDN 在长时间高并发后会限流，短暂退避通常能恢复。
                for (int attempt = 0; attempt < 5 && !offline.load(); ++attempt) {
                    if (!transfer_.receive(0, cancel_)) break;
                    result = httpGet(urls.value(groups[task.asset]) + "/" + chunk.name, proxy_, 120000,
                                     &cancel_, &transfer_);
                    downloaded += result.received;
                    if (result.ok || cancel_.load()) break;
                    retriedBytes += result.received;
                    if (result.status >= 400 && result.status < 500 &&
                        result.status != 408 && result.status != 429) break;
                    if (attempt == 4) {
                        offline = true;
                        break;
                    }
                    if (attempt == 0) emit log(Text::tr("分块传输中断，自动退避重试：") + chunk.name);
                    for (int tick = 0; tick < (10 << attempt) && !cancel_.load() && !offline.load(); ++tick)
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                if (!result.ok) {
                    fail = true;
                    failReason = Text::tr("分块下载失败：") + chunk.name + " " + result.error;
                } else if (chunk.size > 0 && result.body.size() != chunk.size) {
                    fail = true;
                    failReason = Text::tr("分块大小不符：%1（%2 != %3）").arg(chunk.name).arg(result.body.size()).arg(chunk.size);
                }
                QByteArray content;
                if (!fail && !chunk.md5Compressed.isEmpty()) {
                    const QString actual =
                        QString::fromLatin1(QCryptographicHash::hash(result.body, QCryptographicHash::Md5).toHex());
                    if (actual != chunk.md5Compressed) {
                        fail = true;
                        failReason = Text::tr("分块哈希不符：") + chunk.name;
                    }
                }
                if (!fail) {
                    QString zstdError;
                    if (!zstdDecompress(result.body, &content, &zstdError, chunk.sizeDecompressed)) {
                        // 个别分块可能以未压缩形式存放：压缩大小等于解压大小时直接使用原文。
                        if (chunk.sizeDecompressed > 0 && result.body.size() == chunk.sizeDecompressed) {
                            content = result.body;
                        } else {
                            fail = true;
                            failReason = Text::tr("分块解压失败：") + chunk.name + " " + zstdError;
                        }
                    }
                    if (!fail && chunk.sizeDecompressed > 0 && content.size() != chunk.sizeDecompressed) {
                        fail = true;
                        failReason = Text::tr("解压大小不符：%1").arg(chunk.name);
                    } else if (!chunk.md5Decompressed.isEmpty()) {
                        const QString actual = QString::fromLatin1(
                            QCryptographicHash::hash(content, QCryptographicHash::Md5).toHex());
                        if (actual != chunk.md5Decompressed) {
                            fail = true;
                            failReason = Text::tr("解压哈希不符：") + chunk.name;
                        }
                    }
                }
                if (!fail) {
                    if (chunk.offset < 0 || content.isEmpty() ||
                        content.size() > asset.size - chunk.offset) {
                        fail = true;
                        failReason = Text::tr("分块范围越界：") + asset.path + " @" + QString::number(chunk.offset);
                    } else if (!writeAll(fd, content, chunk.offset)) {
                        if (errno == ENOSPC || errno == EDQUOT) diskFull = true;
                        fail = true;
                        failReason = Text::tr("写入失败：") + asset.path + " @" + QString::number(chunk.offset);
                    }
                }
            }
            if (cancel_.load()) break;

            bool verifyNow = false;
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                if (fail && !state.failed) {
                    state.failed = true;
                    if (report.failures.size() < 50) report.failures << failReason;
                }
                if (--state.pending == 0) {
                    if (state.failed) state.file.release();
                    else verifyNow = true;
                }
            }
            if (verifyNow) {
                if (state.file.seal(asset, cancel_)) {
                    ++doneFiles;
                } else {
                    std::lock_guard<std::mutex> lock(stateMutex);
                    if (report.failures.size() < 50) report.failures << Text::tr("暂存文件校验失败：") + asset.path;
                }
                state.file.release();
            }
            std::lock_guard<std::mutex> lock(progressMutex);
            if (!fail) processed += chunk.size;
            const qint64 now = timer.elapsed();
            if (now - lastEmit > 300) {
                lastEmit = now;
                emit progress(processed, totalBytes, doneFiles.load(), report.filesNeeded, transfer_.received());
            }
        }
    };

    const int workerCount = std::max(1, std::min(jobs, static_cast<int>(tasks.size())));
    std::vector<std::jthread> workers;
    workers.reserve(workerCount);
    try {
        for (int i = 0; i < workerCount; ++i) workers.emplace_back(worker);
    } catch (const std::system_error&) {
        // 系统线程资源紧张时让已创建的线程继续处理队列。
        if (workers.empty()) worker();
    }
    for (auto& thread : workers) thread.join();
    meter.request_stop();
    meter.join();
    transfer_.receive(0, cancel_);
    emit progress(processed, totalBytes, doneFiles.load(), report.filesNeeded, transfer_.received());
    report.filesFailed = report.filesNeeded - doneFiles.load();
    report.bytesDownloaded = downloaded.load();
    report.bytesReused = reused.load();
    report.bytesResumed = resumed.load();
    report.notes << Text::tr("实际下载 %1 MiB，旧文件复用节省 %2 MiB，断点续传节省 %3 MiB")
                        .arg(report.bytesDownloaded / 1048576.0, 0, 'f', 2)
                        .arg(report.bytesReused / 1048576.0, 0, 'f', 2)
                        .arg(report.bytesResumed / 1048576.0, 0, 'f', 2);
    if (cancel_.load()) {
        report.canceled = true;
        report.error = Text::tr("已取消");
        report.ok = false;
        emit finished(report);
        return;
    }
    report.ok = report.filesFailed == 0;
    if (!report.ok) {
        if (diskFull.load()) report.error = Text::tr("磁盘空间或配额不足，已保留断点，未替换原文件");
        else report.error = offline.load() ? Text::tr("网络重试已用尽，保留断点，恢复网络后可继续")
                                      : Text::tr("%1 个文件处理失败").arg(report.filesFailed);
        emit finished(report);
        return;
    }

    QVector<UpdateEntry> changes;
    for (int i : neededAssets) {
        const auto& asset = assets_[i];
        changes.append({asset.path, QString::fromLatin1(StagedFile::partNameFor(asset)), asset.md5, asset.size});
    }
    changes += indexCache.obsolete;
    if (managed && category_ == "game" && mainFiles.contains(exe) && mainFiles.contains("pkg_version") &&
        !seen.contains(".version")) {
        const QByteArray data = manifestVersion_.toUtf8() + '\n';
        SophonAsset version{".version", data.size(),
            QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex()), 0, {}};
        if (isNeeded(root + "/.version", version)) {
            StagedFile marker;
            if (!marker.open(root, version) || !writeAll(marker.fd, data, 0) || !marker.seal(version, cancel_)) {
                report.ok = false;
                report.error = Text::tr("版本标记暂存失败，未替换任何文件");
                emit finished(report);
                return;
            }
            changes.append({version.path, QString::fromLatin1(marker.part), version.md5, version.size});
        }
    }
    emit publishing(0, changes.size());
    emit log(Text::tr("正在替换并复核文件…"));
    bool recoveryFailed = false;
    report.ok = publishUpdate(root, changes, cancel_, report.error, [this](int n, int total) {
        if (n == total || n % 100 == 0 || n == 1) emit publishing(n, total);
    }, &recoveryFailed);
    if (!report.ok) {
        // 恢复失败优先显示错误，不能被通用的取消状态掩盖。
        report.canceled = cancel_.load() && !recoveryFailed;
        report.filesDone = 0;
        report.filesFailed = report.filesNeeded;
    } else {
        report.filesDone = doneFiles.load();
        if (!report.error.isEmpty()) report.notes << std::exchange(report.error, {});
        if (patch && !consumed.isEmpty()) {
            if (patch->removeConsumed(consumed))
                report.notes << Text::tr("已清理 %1 个合成成功的差分包").arg(consumed.size());
            else report.notes << Text::tr("部分已用差分包无法清理，可稍后手动清理");
        }
        if (report.patchFallbacks) report.notes << Text::tr("已保留回退的补丁缓存，可按需清理");
        if (managed && !indexCache.save()) report.notes << Text::tr("未能保存分块索引，下次仅按当前清单复用");
    }
    emit finished(report);
}

}  // namespace quaybolt
