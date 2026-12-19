#include "Language.h"
#include "Components.h"
#include "Settings.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

#include "Paths.h"

namespace quaybolt {

QString componentKindId(ComponentKind kind) { return kind == ComponentKind::Umu ? "umu" : "proton"; }

QString componentKindDisplayName(ComponentKind kind) {
    return kind == ComponentKind::Umu ? "UMU" : "DW-Proton";
}

QString componentRoot(ComponentKind kind, const QString& customRoot) {
    return customRoot.isEmpty() ? paths::componentsDir() + "/" + componentKindId(kind) : QDir::cleanPath(customRoot);
}

static bool validEntry(const QString& root, ComponentKind kind) {
    const QFileInfo info(root + (kind == ComponentKind::Umu ? "/umu-run" : "/proton"));
    return info.isFile() && info.isExecutable() &&
           info.canonicalFilePath().startsWith(QDir(root).canonicalPath() + "/");
}

QStringList installedVersions(ComponentKind kind, const QString& customRoot) {
    QStringList versions;
    const QString root = componentRoot(kind, customRoot);
    const QDir dir(root);
    for (const auto& name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (validEntry(root + "/" + name, kind)) versions << name;
    }
    return versions;
}

QString componentPath(ComponentKind kind, const QString& root, const QString& version) {
    return componentRoot(kind, root) + "/" + version + (kind == ComponentKind::Umu ? "/umu-run" : "");
}

bool componentAvailable(ComponentKind kind, const QString& path) {
    if (path.isEmpty()) return false;
    const QFileInfo entry(path + (kind == ComponentKind::Umu ? "" : "/proton"));
    return entry.isFile() && entry.isExecutable();
}

QString componentVersionLabel(ComponentKind kind, const ComponentConfig& config) {
    if (config.path.isEmpty()) return Text::tr("未配置");
    if (!config.version.isEmpty()) return config.version;
    const auto dir = kind == ComponentKind::Umu ? QFileInfo(config.path).dir() : QDir(config.path);
    const auto version = guessVersionFromName(dir.dirName());
    return version.isEmpty() ? Text::tr("版本未知") : version + Text::tr("（按目录名）");
}

void detectComponent(ComponentKind kind, ComponentConfig& config) {
    const auto versions = installedVersions(kind, config.installRoot);
    if (config.path.isEmpty()) {
        const auto* release = recommendedRelease(kind);
        if (release && versions.contains(release->version)) config.version = release->version;
        else if (versions.size() == 1) config.version = versions.first();
        else { config.version.clear(); return; }
        config.path = componentPath(kind, config.installRoot, config.version);
    } else {
        for (const auto& version : versions) {
            if (componentPath(kind, config.installRoot, version) == config.path) {
                config.version = version;
                return;
            }
        }
    }
}

const QVector<ComponentRelease>& recommendedReleases() {
    // UMU：官方发布的 zipapp 压缩包，解包后为 umu/umu-run。
    // DW-Proton：官方 11.0-18 的 tar.xz，官方同时发布 sha512 校验值；
    // 这里固定的是下载后自行计算的 SHA256（已用官方 sha512 核对）。
    static const QVector<ComponentRelease> releases = {
        {
            .kind = ComponentKind::Umu,
            .version = "1.4.4",
            .url = "https://github.com/Open-Wine-Components/umu-launcher/releases/download/1.4.4/"
                   "umu-launcher-1.4.4-zipapp.tar",
            .sha256 = "eb590691841f7fad3fc3ad8fd5db4ccb87849fe7948e62b28ece7a4ee48cc851",
            .size = 430080,
            .note = Text::tr("Open Wine Components 官方 zipapp"),
        },
        {
            .kind = ComponentKind::Proton,
            .version = "11.0-18",
            .url = "https://github.com/dawn-winery/dwproton-mirror/releases/download/dwproton-11.0-18/"
                   "dwproton-11.0-18-x86_64.tar.xz",
            .sha256 = "bfa4a6342238d0b88ab9588da3fd51ec69637008dfd82c2e2775a438e19e5290",
            .size = 342163436,
            .note = Text::tr("Dawn Wine 官方发布（镜像仓库）"),
        },
    };
    return releases;
}

const ComponentRelease* recommendedRelease(ComponentKind kind) {
    for (const auto& release : recommendedReleases()) {
        if (release.kind == kind) return &release;
    }
    return nullptr;
}

QString guessVersionFromName(const QString& name) {
    const QString base = QFileInfo(name).fileName();
    static const QRegularExpression versionPattern(R"((\d+\.\d+(?:\.\d+)?(?:-\d+)?))");
    const auto match = versionPattern.match(base);
    return match.hasMatch() ? match.captured(1) : QString();
}

namespace {

QString sha256OfFile(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) *error = Text::tr("无法读取文件：") + file.errorString();
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        if (error != nullptr) *error = Text::tr("读取文件失败：") + file.errorString();
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}

// 用系统 tar/unzip 解包，返回是否成功。tar 同时支持 .tar.gz 和 .tar.xz。
bool isValidVersionName(const QString& version) {
    static const QRegularExpression pattern(R"(^[0-9A-Za-z][0-9A-Za-z._-]*$)");
    return pattern.match(version).hasMatch() && version != "." && version != "..";
}

bool extractArchive(const QString& archive, const QString& destination, QString* error,
                    std::atomic_bool* cancel) {
    const QString lower = archive.toLower();
    QString program;
    QStringList arguments;
    if (lower.endsWith(".zip")) {
        program = QStandardPaths::findExecutable("unzip");
        arguments << "-q" << archive << "-d" << destination;
    } else {
        program = QStandardPaths::findExecutable("tar");
        arguments << "-xf" << archive << "-C" << destination;
    }
    if (program.isEmpty()) {
        if (error != nullptr) *error = Text::tr("系统缺少解包工具（tar/unzip）");
        return false;
    }
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForStarted(10'000)) {
        if (error != nullptr) *error = Text::tr("无法启动解包工具");
        return false;
    }
    // 分片等待，取消时立即结束解包进程；同时保留整体超时。
    QElapsedTimer timer;
    timer.start();
    while (!process.waitForFinished(200)) {
        if (cancel != nullptr && cancel->load()) {
            process.kill();
            process.waitForFinished(2000);
            if (error != nullptr) *error = Text::tr("解包已取消");
            return false;
        }
        if (timer.elapsed() > 600'000) {
            process.kill();
            process.waitForFinished(2000);
            if (error != nullptr) *error = Text::tr("解包超时：") + archive;
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error != nullptr) {
            *error = Text::tr("解包失败：") + QString::fromUtf8(process.readAllStandardError()).trimmed();
        }
        return false;
    }
    if (process.exitCode() != 0) {
        if (error != nullptr) {
            *error = Text::tr("解包失败：") + QString::fromUtf8(process.readAllStandardError()).trimmed();
        }
        return false;
    }
    return true;
}

// 在解包结果中找组件入口，返回组件根目录。
QString locateComponentRoot(const QString& staging, ComponentKind kind) {
    if (validEntry(staging, kind)) return staging;
    for (const auto& entry : QDir(staging).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        const QString path = staging + "/" + entry;
        if (validEntry(path, kind)) return path;
    }
    return {};
}

}  // namespace

ComponentInstaller::ComponentInstaller(ComponentKind kind, QString archivePath, QString expectedSha256,
                                       QString version, QString customRoot, QObject* parent)
    : QObject(parent),
      kind_(kind),
      archivePath_(std::move(archivePath)),
      expectedSha256_(std::move(expectedSha256)),
      version_(std::move(version)), customRoot_(std::move(customRoot)) {}

void ComponentInstaller::requestCancel() { cancel_.store(true); }

void ComponentInstaller::run() {
    InstallResult result;
    result.kind = componentKindDisplayName(kind_);

    if (version_.isEmpty()) version_ = guessVersionFromName(archivePath_);
    if (version_.isEmpty()) {
        result.error = Text::tr("无法确定组件版本，请在安装时填写版本号");
        emit finished(result);
        return;
    }
    if (!isValidVersionName(version_)) {
        result.error = Text::tr("版本名只能包含字母、数字、点、下划线和连字符：") + version_;
        emit finished(result);
        return;
    }
    if (!QFileInfo(archivePath_).isFile()) {
        result.error = Text::tr("组件压缩包不存在：") + archivePath_;
        emit finished(result);
        return;
    }

    emit progress(Text::tr("校验哈希"), 5);
    if (!expectedSha256_.isEmpty()) {
        QString error;
        const QString actual = sha256OfFile(archivePath_, &error);
        if (actual.isEmpty() || actual.compare(expectedSha256_, Qt::CaseInsensitive) != 0) {
            result.error = error.isEmpty()
                               ? Text::tr("压缩包哈希不匹配：期望 %1，实际 %2").arg(expectedSha256_, actual)
                               : error;
            emit finished(result);
            return;
        }
    }
    if (cancel_.load()) {
        result.error = Text::tr("安装已取消");
        emit finished(result);
        return;
    }

    const QString targetRoot = componentRoot(kind_, customRoot_);
    if (!QDir::isAbsolutePath(targetRoot)) {
        result.error = Text::tr("组件安装目录必须使用绝对路径");
        emit finished(result);
        return;
    }
    const QString target = targetRoot + "/" + version_;
    if (QFileInfo::exists(target)) {
        result.error = Text::tr("%1 %2 已存在，未覆盖").arg(componentKindDisplayName(kind_), version_);
        emit finished(result);
        return;
    }

    // 暂存目录必须与目标在同一文件系统，rename 才能保持原子性。
    QString error;
    if (paths::ensureDir(targetRoot, &error).isEmpty()) {
        result.error = error;
        emit finished(result);
        return;
    }
    const QString staging = targetRoot + "/.staging-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (paths::ensureDir(staging, &error).isEmpty()) {
        result.error = error;
        emit finished(result);
        return;
    }

    emit progress(Text::tr("解包"), 30);
    if (!extractArchive(archivePath_, staging, &error, &cancel_)) {
        result.error = error;
        QDir(staging).removeRecursively();
        emit finished(result);
        return;
    }
    if (cancel_.load()) {
        QDir(staging).removeRecursively();
        result.error = Text::tr("安装已取消");
        emit finished(result);
        return;
    }

    emit progress(Text::tr("检查组件入口"), 70);
    const QString root = locateComponentRoot(staging, kind_);
    if (root.isEmpty()) {
        QDir(staging).removeRecursively();
        result.error = Text::tr("压缩包中缺少可执行的 %1 入口文件，请检查执行权限")
                           .arg(kind_ == ComponentKind::Umu ? "umu-run" : "proton");
        emit finished(result);
        return;
    }

    emit progress(Text::tr("安装"), 90);
    // 先移动到同级临时名，再改名为最终目录，避免中断留下半个版本。
    const QString incoming =
        targetRoot + "/." + version_ + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".incoming";
    QDir(incoming).removeRecursively();
    const bool moved = QDir().rename(root, incoming);
    QDir(staging).removeRecursively();
    if (!moved) {
        result.error = Text::tr("无法移动到组件目录：") + incoming;
        emit finished(result);
        return;
    }
    if (!QDir().rename(incoming, target)) {
        QDir(incoming).removeRecursively();
        result.error = Text::tr("安装失败：无法创建版本目录 ") + target;
        emit finished(result);
        return;
    }

    emit progress(Text::tr("完成"), 100);
    result.ok = true;
    result.installedPath = target;
    result.version = version_;
    emit finished(result);
}

}  // namespace quaybolt
