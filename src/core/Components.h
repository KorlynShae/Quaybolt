#pragma once

#include <QObject>
#include <QString>
#include <atomic>

namespace quaybolt {

enum class ComponentKind { Umu, Proton };
QString componentKindId(ComponentKind kind);        // umu / proton
QString componentKindDisplayName(ComponentKind kind);  // UMU / DW-Proton

struct ComponentConfig;
QString componentPath(ComponentKind kind, const QString& root, const QString& version);
bool componentAvailable(ComponentKind kind, const QString& path);
QString componentVersionLabel(ComponentKind kind, const ComponentConfig& config);
void detectComponent(ComponentKind kind, ComponentConfig& config);

struct InstallResult {
    bool ok = false;
    QString error;
    QString installedPath;
    QString version;
    QString kind;
};

// 从一个本地压缩包安装组件。流程：校验哈希 → 解包到暂存目录 → 验证入口 →
// 原子移动到 <components>/<kind>/<version>。失败不会影响已安装的旧版本。
class ComponentInstaller : public QObject {
    Q_OBJECT
public:
    ComponentInstaller(ComponentKind kind, QString archivePath, QString expectedSha256, QString version,
                       QString customRoot = {}, QObject* parent = nullptr);

    void requestCancel();

public slots:
    void run();

signals:
    void progress(const QString& stage, int percent);
    void finished(quaybolt::InstallResult result);

private:
    ComponentKind kind_;
    QString archivePath_;
    QString expectedSha256_;
    QString version_;
    QString customRoot_;
    std::atomic_bool cancel_{false};
};

// 从文件名或 URL 推断版本号，例如 umu-launcher-1.4.4.tar.gz → 1.4.4。
QString guessVersionFromName(const QString& name);

// 首版固定的组件发布物。地址与 SHA256 来自官方发布，2026-12-13 核对。
struct ComponentRelease {
    ComponentKind kind;
    QString version;   // 安装后的版本目录名
    QString url;
    QString sha256;
    qint64 size = 0;
    QString note;      // 来源与说明，展示在界面
};

// 已安装的版本目录名（存在入口文件才算）。
QString componentRoot(ComponentKind kind, const QString& customRoot = {});
QStringList installedVersions(ComponentKind kind, const QString& customRoot = {});

const QVector<ComponentRelease>& recommendedReleases();
const ComponentRelease* recommendedRelease(ComponentKind kind);

}  // namespace quaybolt

Q_DECLARE_METATYPE(quaybolt::InstallResult)
