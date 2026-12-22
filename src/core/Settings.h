#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <optional>
#include <QStringList>

#include "Catalog.h"

namespace quaybolt {

enum class ProxyMode { Inherit, Direct, Custom };

QString proxyModeId(ProxyMode mode);             // inherit / direct / custom
QString proxyModeDisplayName(ProxyMode mode);    // 界面文字
std::optional<ProxyMode> parseProxyMode(const QString& text);
// 代理变量名的全部大小写变体，直连时逐个清除。
QStringList proxyVariableNames();

struct ProxySetting {
    ProxyMode mode = ProxyMode::Inherit;
    QString url;  // 仅 Custom 使用
};

struct RegionConfig {
    QString installDir;    // 区服目录（可执行文件所在目录）
    QString winePrefix;    // 栈跃按游戏和区服管理的路径
    QString legacyPrefix;  // 仅供首次迁移，不传给 UMU
    QString language;      // 启动器首选语音包标识，按游戏和区服保存
};

struct GameConfig {
    Region region = Region::China;                 // 上次选择的区服
    QMap<QString, RegionConfig> regions;           // key 为 china / global
    bool gamescope = true;  // 锁定偏好，启动时检查 Gamescope 是否可用
    QStringList gamescopeArgs;
    QStringList extraArgs;
    QMap<QString, QString> environment;
    QString umuVersion;     // 组件 ID 或旧版目录名，空值跟随全局
    QString protonVersion;  // 同上
};

struct ComponentEntry {
    QString id;
    QString path;
    QString version;
    bool managed = false;
};

struct ComponentConfig {
    QString path;     // umu-run 或 Proton 版本目录
    QString version;  // 展示用版本号
    QString installRoot;  // 空值使用默认组件目录
    QString currentId;
    QList<ComponentEntry> entries;
    bool indexed = false;
};

struct Settings {
    static constexpr int defaultShaderCacheGiB = 10;
    static constexpr int maxShaderCacheGiB = 1024;
    int shaderCacheGiB = defaultShaderCacheGiB;  // 0 沿用系统缓存策略
    QString theme = "system";
    QString uiLanguage = "system";
    QString libraryRoot;
    ComponentConfig umu;
    ComponentConfig proton;
    ProxySetting componentProxy;
    ProxySetting gameProxy;
    QMap<QString, GameConfig> games;

    // 读取失败后禁止自动覆盖。仅在用户主动保存设置并备份原件后解除保护。
    bool recoveryRequired = false;
    static QString startupLanguage();
    static Settings load();
    // 读取失败时返回默认配置，并给出原因（不覆盖磁盘上的文件）。
    static Settings load(QString* warning);
    bool save(QString* error = nullptr) const;

    // 取得某游戏的配置，缺失时补默认值。
    GameConfig& game(const QString& gameId);
    const GameConfig* findGameConfig(const QString& gameId) const;

    // 某游戏某区服的实际配置（含默认路径回退）。
    RegionConfig regionConfig(const GameDescriptor& game, Region region) const;
};

// 创建首次运行的默认配置。
Settings makeDefaultSettings();

}  // namespace quaybolt
