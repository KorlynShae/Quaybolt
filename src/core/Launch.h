#pragma once

#include <QMap>
#include <QSize>
#include <QString>
#include <QStringList>

#include "Catalog.h"
#include "Settings.h"

namespace quaybolt {

// 启动链：quaybolt -> [gamescope] -> umu-run -> DW-Proton -> 游戏。
struct LaunchPlan {
    QString program;                   // 实际执行的程序（gamescope 或 umu-run）
    QStringList args;                  // 不含 program 的命令行参数
    QString workingDirectory;          // 游戏可执行文件所在目录
    QMap<QString, QString> setEnv;     // 需要设置的环境变量
    QStringList unsetEnv;              // 需要删除的环境变量（直连时的代理）
    QStringList notes;                 // 写入日志的说明，不含凭据
    QStringList managedCacheDirs;     // 仅在真正启动时创建，预览不写盘
    QStringList managedCacheKeys;     // 创建失败时仅撤回自动设置的变量
    QString gameExecutable;            // 游戏可执行文件绝对路径
};

struct LaunchRequest {
    QString gameId;
    Region region;
    QString gameDirectory;
    QString umuPath;       // umu-run 可执行文件
    QString protonPath;    // DW-Proton 版本目录
    QString winePrefix;
    QStringList gameArgs;
    QMap<QString, QString> extraEnv;
    ProxyMode proxyMode = ProxyMode::Inherit;
    QString proxyUrl;
    bool gamescope = false;
    QStringList gamescopeArgs;
    int shaderCacheGiB = Settings::defaultShaderCacheGiB;
};

struct PlanResult {
    bool ok = false;
    LaunchPlan plan;
    QString errorStage;    // 组件 / 安装 / 前缀 / 网络
    QString errorMessage;

    static PlanResult success(LaunchPlan plan);
    static PlanResult failure(QString stage, QString message);
};

// 解析实际使用的组件路径：游戏配置了版本时优先用该版本，否则跟随全局设置。
QString resolvedUmuPath(const Settings& settings, const GameDescriptor& game);
QString resolvedProtonPath(const Settings& settings, const GameDescriptor& game);

PlanResult buildLaunchPlan(const LaunchRequest& request);
PlanResult buildLaunchPlan(const Settings& settings, const GameDescriptor& game, Region region,
                           QSize screenSize = {});

// 供界面和日志展示的完整命令与环境，代理凭据已打码。
QString describePlan(const LaunchPlan& plan);
// 打码后的代理地址，用于日志。
QString redactProxyUrl(const QString& url);

}  // namespace quaybolt
