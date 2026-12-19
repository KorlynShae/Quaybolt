#include "Language.h"
#include "Verify.h"
#include "GameDownload.h"
#include "GameDirectoryLock.h"
#include "VoicePacks.h"

#include <algorithm>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace quaybolt {

namespace {

constexpr int kMaxIssues = 500;
constexpr qint64 kChunkSize = 1 << 20;  // 1 MiB

bool isPlausibleMd5(const QString& value) {
    if (value.size() != 32) return false;
    for (const QChar ch : value) {
        if ((ch < '0' || ch > '9') && (ch.toLower() < 'a' || ch.toLower() > 'f')) return false;
    }
    return true;
}

bool appendEntry(Manifest& manifest, QSet<QString>& seen, const ManifestEntry& entry) {
    if (entry.path.isEmpty() || entry.path.contains(QChar::Null) || entry.size < 0 ||
        seen.contains(entry.path) || QDir::cleanPath(entry.path) != entry.path) {
        manifest.error = Text::tr("清单条目缺少有效路径或大小，或路径重复：") + entry.path;
        manifest.entries.clear();
        return false;
    }
    seen.insert(entry.path);
    manifest.entries.push_back(entry);
    return true;
}

QString readLocalVersion(const QString& gameDir) {
    QFile file(gameDir + "/.version");
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

}  // namespace

Manifest loadPkgVersion(const QString& gameDir) {
    Manifest manifest;
    manifest.source = gameDir + "/pkg_version";
    manifest.version = readLocalVersion(gameDir);

    QFile file(manifest.source);
    if (!file.exists()) {
        manifest.error = Text::tr("游戏目录缺少 pkg_version，无法确定文件清单");
        return manifest;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        manifest.error = Text::tr("无法读取 pkg_version：") + file.errorString();
        return manifest;
    }

    QSet<QString> seen;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty()) continue;
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            manifest.error = Text::tr("pkg_version 格式无法解析");
            manifest.entries.clear();
            return manifest;
        }
        const QJsonObject object = document.object();
        ManifestEntry entry;
        entry.path = object.value("remoteName").toString();
        entry.size = object.value("fileSize").toInteger(-1);
        entry.md5 = object.value("md5").toString().toLower();
        if (!appendEntry(manifest, seen, entry)) return manifest;
    }

    if (file.error() != QFileDevice::NoError) {
        manifest.error = Text::tr("读取 pkg_version 失败：") + file.errorString();
        return manifest;
    }
    if (manifest.entries.isEmpty()) {
        manifest.error = Text::tr("pkg_version 中没有可用条目");
        return manifest;
    }
    manifest.ok = true;
    return manifest;
}

Manifest loadJsonManifest(const QString& path) {
    Manifest manifest;
    manifest.source = path;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        manifest.error = Text::tr("无法读取清单：") + file.errorString();
        return manifest;
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        manifest.error = Text::tr("清单格式有误：") + parseError.errorString();
        return manifest;
    }
    const QJsonObject root = document.object();
    manifest.version = root.value("version").toString();
    QSet<QString> seen;
    for (const auto& value : root.value("files").toArray()) {
        const QJsonObject object = value.toObject();
        ManifestEntry entry;
        entry.path = object.value("path").toString();
        entry.size = object.value("size").toInteger(-1);
        entry.md5 = object.value("md5").toString().toLower();
        if (!appendEntry(manifest, seen, entry)) return manifest;
    }
    if (manifest.entries.isEmpty()) {
        manifest.error = Text::tr("清单中没有可用条目");
        return manifest;
    }
    manifest.ok = true;
    return manifest;
}

Verifier::Verifier(QString gameDir, QString customManifestPath, QString voiceSummary, QObject* parent)
    : QObject(parent),
      gameDir_(std::move(gameDir)),
      customManifest_(std::move(customManifestPath)),
      voiceSummary_(std::move(voiceSummary)) {}

void Verifier::requestCancel() { cancel_.store(true); }

void Verifier::setLocalTarget(const GameDescriptor& game, Region region) {
    gameId_ = game.id;
    region_ = region;
    official_ = false;
}

void Verifier::useOfficialManifest(const QString& game, Region region, const ProxySetting& proxy) {
    official_ = true;
    gameId_ = game;
    region_ = region;
    proxy_ = proxy;
}

Manifest Verifier::officialManifest() {
    Manifest result;
    result.source = Text::tr("官方 Sophon 清单");
    const auto* game = findGame(gameId_);
    if (!game) {
        result.error = Text::tr("未知游戏");
        return result;
    }
    const auto packs = detectVoicePacks(*game, region_, gameDir_);
    QStringList categories{"game"};
    for (const auto& pack : packs) categories << pack.id;
    const QString exe = game->executableFor(region_);
    const QString local = readLocalVersion(gameDir_);
    QSet<QString> seen;
    for (const auto& category : categories) {
        if (cancel_.load()) return result;
        emit log(Text::tr("正在读取官方清单 · ") + (category == "game" ? Text::tr("游戏本体") : voiceName(category)));
        GameDownloader source(gameId_, region_, gameDir_, proxy_, 1, true, true, category);
        QVector<SophonAsset> assets;
        QString version;
        if (!source.readManifest(assets, version, result.error, cancel_)) return result;
        if (result.version.isEmpty()) result.version = version;
        if (version != result.version || (!local.isEmpty() && version != local)) {
            result.error = Text::tr("本地版本 %1 与官方清单 %2 不一致，或清单版本发生变更").arg(local, version);
            return result;
        }
        bool matchedExe = false;
        const auto before = result.entries.size();
        for (const auto& asset : std::as_const(assets)) {
            if (!asset.size && asset.chunks.isEmpty() && (asset.type == 1 || asset.path.endsWith('/'))) continue;
            if (QDir::isAbsolutePath(asset.path) ||
                asset.path.split('/').contains("..")) {
                result.error = Text::tr("官方清单条目异常：") + asset.path;
                return result;
            }
            if (category == "game" && asset.path == exe) {
                QFile file(gameDir_ + "/" + exe);
                QCryptographicHash hash(QCryptographicHash::Md5);
                if (QFileInfo(file).isFile() && !QFileInfo(file).isSymLink() && file.open(QIODevice::ReadOnly)) {
                    while (!file.atEnd()) {
                        if (cancel_.load()) return result;
                        const auto data = file.read(kChunkSize);
                        if (data.isEmpty()) break;
                        hash.addData(data);
                    }
                    matchedExe = file.error() == QFileDevice::NoError && file.pos() == asset.size &&
                                 hash.result().toHex() == asset.md5.toLatin1();
                }
            }
            QString path = asset.path;
            if (category != "game" && !QFileInfo::exists(gameDir_ + "/" + path)) {
                const QString alt = path.contains("/StreamingAssets/") ?
                    QString(path).replace("/StreamingAssets/", "/Persistent/") :
                    QString(path).replace("/Persistent/", "/StreamingAssets/");
                if (QFileInfo::exists(gameDir_ + "/" + alt)) path = alt;
            }
            if (!appendEntry(result, seen, {path, asset.size, asset.md5})) return result;
        }
        if (category == "game" && !matchedExe) {
            result.error = Text::tr("本地可执行文件与所选区服官方版本不匹配，请检查区服、版本或文件完整性");
            return result;
        }
        if (result.entries.size() == before) {
            result.error = Text::tr("清单没有可校验的文件：") + category;
            return result;
        }
    }
    result.source += "（" + categories.join("、") + "）";
    result.ok = true;
    return result;
}

void Verifier::run() {
    VerifyReport report;

    GameDirectoryLock lock;
    if (!lock.acquire(gameDir_, GameDirectoryLock::Mode::Read, &report.error)) {
        report.statusText = Text::tr("无法完整校验");
        emit finished(report);
        return;
    }
    Manifest manifest;
    if (official_) {
        manifest = officialManifest();
    } else if (!customManifest_.isEmpty()) {
        manifest = loadJsonManifest(customManifest_);
        const QString local = readLocalVersion(gameDir_);
        if (manifest.ok && (local.isEmpty() || manifest.version.isEmpty() || local != manifest.version)) {
            manifest.ok = false;
            manifest.error = Text::tr("本地版本（%1）与清单版本（%2）不匹配或缺失").arg(local, manifest.version);
        }
    } else {
        manifest = loadPkgVersion(gameDir_);
    }

    if (cancel_.load()) {
        report.status = VerifyReport::Status::Canceled;
        report.statusText = Text::tr("已取消");
        emit finished(report);
        return;
    }
    bool unknownRegion = false;
    if (manifest.ok && !official_ && !gameId_.isEmpty()) {
        const auto* game = findGame(gameId_);
        const QString exe = game ? game->executableFor(region_) : QString();
        const auto& entries = manifest.entries;
        const auto entry = std::find_if(entries.cbegin(), entries.cend(),
            [&](const ManifestEntry& item) { return item.path == exe; });
        if (!game || entry == entries.cend() || entry->size <= 0 || !isPlausibleMd5(entry->md5)) {
            manifest.ok = false;
            manifest.error = Text::tr("清单缺少所选游戏及区服的有效入口：") + exe + Text::tr("。请检查安装目录或使用官方校验");
        } else if (game->chinaExe == game->globalExe) {
            unknownRegion = true;
            report.notes << Text::tr("两个区服使用同名可执行文件，离线仅检查本地文件。请用官方校验确认区服。");
        }
    }
    if (!manifest.ok) {
        report.status = VerifyReport::Status::Incomplete;
        report.statusText = Text::tr("无法完整校验");
        report.error = manifest.error;
        report.manifestSource = manifest.source;
        report.version = manifest.version;
        emit finished(report);
        return;
    }

    report.manifestSource = manifest.source;
    report.version = manifest.version;
    report.total = manifest.entries.size();
    for (const auto& entry : manifest.entries) {
        if (entry.size > INT64_MAX - report.bytesTotal) {
            report.statusText = Text::tr("无法完整校验");
            report.error = Text::tr("清单文件总大小溢出");
            emit finished(report);
            return;
        }
        report.bytesTotal += entry.size;
    }

    const QString root = QDir(gameDir_).canonicalPath();
    QElapsedTimer throttle;
    throttle.start();
    qint64 lastEmit = 0;
    emit log(Text::tr("清单已就绪 · %1 个文件 · %2 MiB").arg(report.total).arg(report.bytesTotal / 1048576));
    qint64 nextLog = 0;
    auto logFile = [&](const QString& path) {
        if (throttle.elapsed() < nextLog) return;
        nextLog = throttle.elapsed() + 1500;
        emit log(Text::tr("正在校验 %1/%2 · %3").arg(report.checked + 1).arg(report.total).arg(path));
    };

    for (const auto& entry : manifest.entries) {
        if (cancel_.load()) {
            report.status = VerifyReport::Status::Canceled;
            report.statusText = Text::tr("已取消");
            emit finished(report);
            return;
        }

        logFile(entry.path);
        // 清单来自游戏目录，仍按不可信输入处理：只允许相对路径。
        if (entry.path.isEmpty() || QDir::isAbsolutePath(entry.path) ||
            entry.path.startsWith('/') || entry.path.split('/').contains("..")) {
            ++report.unreadable;
            VerifyIssue issue;
            issue.kind = VerifyIssue::Kind::Unreadable;
            issue.path = entry.path;
            issue.detail = Text::tr("清单路径非法，已跳过");
            if (report.issues.size() < kMaxIssues) {
                report.issues.push_back(std::move(issue));
            } else {
                ++report.issuesTruncated;
            }
            ++report.checked;
            continue;
        }
        const QString absolute = QDir(gameDir_).filePath(entry.path);
        const QFileInfo info(absolute);
        auto addIssue = [&report](VerifyIssue issue) {
            if (report.issues.size() < kMaxIssues) {
                report.issues.push_back(std::move(issue));
            } else {
                ++report.issuesTruncated;
            }
        };

        if (!info.exists()) {
            ++report.missing;
            VerifyIssue issue;
            issue.kind = VerifyIssue::Kind::Missing;
            issue.path = entry.path;
            issue.expectedSize = entry.size;
            addIssue(issue);
        } else if (!info.isFile() || root.isEmpty() || !info.canonicalFilePath().startsWith(root + "/")) {
            ++report.unreadable;
            VerifyIssue issue;
            issue.kind = VerifyIssue::Kind::Unreadable;
            issue.path = entry.path;
            issue.detail = Text::tr("不是游戏目录内的普通文件");
            addIssue(issue);
        } else if (info.size() != entry.size) {
            ++report.sizeMismatch;
            VerifyIssue issue;
            issue.kind = VerifyIssue::Kind::SizeMismatch;
            issue.path = entry.path;
            issue.expectedSize = entry.size;
            issue.actualSize = info.size();
            addIssue(issue);
            report.bytesChecked += info.size();
        } else if (!entry.md5.isEmpty() && isPlausibleMd5(entry.md5)) {
            QFile file(absolute);
            if (!file.open(QIODevice::ReadOnly)) {
                ++report.unreadable;
                VerifyIssue issue;
                issue.kind = VerifyIssue::Kind::Unreadable;
                issue.path = entry.path;
                issue.detail = Text::tr("无法打开：") + file.errorString();
                addIssue(issue);
            } else {
                QCryptographicHash hash(QCryptographicHash::Md5);
                qint64 consumed = 0;
                bool readError = false;
                while (!file.atEnd()) {
                    if (cancel_.load()) break;
                    const QByteArray chunk = file.read(kChunkSize);
                    if (chunk.isEmpty() && file.error() != QFileDevice::NoError) {
                        readError = true;
                        break;
                    }
                    hash.addData(chunk);
                    consumed += chunk.size();
                    report.bytesChecked += chunk.size();
                    const qint64 now = throttle.elapsed();
                    if (now - lastEmit > 100) {
                        lastEmit = now;
                        logFile(entry.path);
                        emit progress(report.checked, report.total, report.bytesChecked, report.bytesTotal);
                    }
                }
                if (cancel_.load()) {
                    report.status = VerifyReport::Status::Canceled;
                    report.statusText = Text::tr("已取消");
                    emit finished(report);
                    return;
                }
                if (readError || consumed != entry.size) {
                    ++report.unreadable;
                    VerifyIssue issue;
                    issue.kind = VerifyIssue::Kind::Unreadable;
                    issue.path = entry.path;
                    issue.detail = Text::tr("读取长度不足，文件可能被修改");
                    addIssue(issue);
                } else {
                    const QString actual = QString::fromLatin1(hash.result().toHex());
                    if (actual != entry.md5) {
                        ++report.hashMismatch;
                        VerifyIssue issue;
                        issue.kind = VerifyIssue::Kind::HashMismatch;
                        issue.path = entry.path;
                        issue.expectedSize = entry.size;
                        issue.actualSize = consumed;
                        issue.expectedHash = entry.md5;
                        issue.actualHash = actual;
                        addIssue(issue);
                    }
                }
            }
        } else {
            // 清单没有可用的 md5：只能核对存在性和大小。
            ++report.unverified;
            if (!report.notes.contains(Text::tr("部分文件缺少哈希，仅核对存在性与大小"))) {
                report.notes << Text::tr("部分文件缺少哈希，仅核对存在性与大小");
            }
        }

        ++report.checked;
        const qint64 now = throttle.elapsed();
        if (now - lastEmit > 100) {
            lastEmit = now;
            emit progress(report.checked, report.total, report.bytesChecked, report.bytesTotal);
        }
    }

    // 语音包是独立组件，不在 pkg_version 的覆盖范围内，单独提示。
    if (!official_ && !voiceSummary_.isEmpty()) {
        report.notes << Text::tr("已安装语音包：%1（不在 pkg_version 覆盖范围内，本次未校验）").arg(voiceSummary_);
    }

    const bool hasProblems = report.missing + report.sizeMismatch + report.hashMismatch + report.unreadable > 0;
    if (hasProblems) {
        report.status = VerifyReport::Status::Problems;
        report.statusText = Text::tr("发现问题");
    } else if (report.unverified > 0) {
        // 有文件只能核对大小，不能宣称完整通过。
        report.status = VerifyReport::Status::Incomplete;
        report.statusText = Text::tr("无法完整校验");
        report.error = Text::tr("%1 个文件缺少可用哈希").arg(report.unverified);
    } else {
        report.status = VerifyReport::Status::Passed;
        report.statusText = unknownRegion ? Text::tr("本地文件通过（区服未确认）") : Text::tr("通过");
    }
    emit finished(report);
}

}  // namespace quaybolt
