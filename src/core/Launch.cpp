#include "Language.h"
#include "Launch.h"
#include "ComponentRegistry.h"

#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>

#include "Paths.h"

namespace quaybolt {

PlanResult PlanResult::success(LaunchPlan plan) {
    PlanResult result;
    result.ok = true;
    result.plan = std::move(plan);
    return result;
}

PlanResult PlanResult::failure(QString stage, QString message) {
    PlanResult result;
    result.ok = false;
    result.errorStage = std::move(stage);
    result.errorMessage = std::move(message);
    return result;
}

QString redactProxyUrl(const QString& url) {
    const int scheme = url.indexOf("://");
    if (scheme < 0) return url;
    const int at = url.lastIndexOf('@');
    if (at < 0 || at < scheme) return url;
    return url.left(scheme + 3) + "***@" + url.mid(at + 1);
}

namespace {

bool isExecutableFile(const QString& path) {
    const QFileInfo info(path);
    return info.isFile() && info.isExecutable();
}

QString absolutePath(const QString& path) {
    if (path.isEmpty()) return {};
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

void configureShaderCache(LaunchPlan& plan, const LaunchRequest& request) {
    const int size = request.shaderCacheGiB;
    if (size <= 0 || size > Settings::maxShaderCacheGiB) return;

    const QString root = absolutePath(paths::cacheDir()) + "/shaders/" + request.gameId
                       + "/" + regionId(request.region);
    // 不覆盖高级设置或外部启动器指定的目录，也不改变其容量策略。
    auto add = [&](const QString& key, const QString& value) {
        if (plan.setEnv.contains(key) || qEnvironmentVariableIsSet(key.toUtf8().constData())) return false;
        plan.setEnv.insert(key, value);
        plan.managedCacheKeys << key;
        return true;
    };
    auto directory = [&](const QString& key, const QString& subdir) {
        const QString path = root + "/" + subdir;
        if (!add(key, path)) return false;
        plan.managedCacheDirs << path;
        return true;
    };
    if (directory("__GL_SHADER_DISK_CACHE_PATH", "nvidia")) {
        add("__GL_SHADER_DISK_CACHE", "1");
        add("__GL_SHADER_DISK_CACHE_SIZE", QString::number(qint64(size) << 30));
    }
    if (directory("MESA_SHADER_CACHE_DIR", "mesa"))
        add("MESA_SHADER_CACHE_MAX_SIZE", QString::number(size) + "G");
    directory("DXVK_SHADER_CACHE_PATH", "dxvk");
}

}  // namespace

QString resolvedUmuPath(const Settings& settings, const GameDescriptor& game) {
    const GameConfig* config = settings.findGameConfig(game.id);
    return componentSelection(settings.umu, ComponentKind::Umu, config ? config->umuVersion : QString());
}

QString resolvedProtonPath(const Settings& settings, const GameDescriptor& game) {
    const GameConfig* config = settings.findGameConfig(game.id);
    return componentSelection(settings.proton, ComponentKind::Proton, config ? config->protonVersion : QString());
}

PlanResult buildLaunchPlan(const LaunchRequest& request) {
    const GameDescriptor* game = findGame(request.gameId);
    if (game == nullptr) return PlanResult::failure(Text::tr("参数"), Text::tr("未知游戏 ID：") + request.gameId);

    // 阶段一：兼容组件。
    const QString umuRun = absolutePath(request.umuPath);
    if (umuRun.isEmpty() || !isExecutableFile(umuRun)) {
        return PlanResult::failure(Text::tr("组件"), Text::tr("UMU 不可用：找不到可执行文件 ") +
                                              (request.umuPath.isEmpty() ? Text::tr("（未设置）") : umuRun));
    }
    const QString protonPath = absolutePath(request.protonPath);
    if (protonPath.isEmpty() || !isExecutableFile(protonPath + "/proton")) {
        return PlanResult::failure(Text::tr("组件"), Text::tr("DW-Proton 不可用：目录中缺少可执行的 proton 文件 ") +
                                              (request.protonPath.isEmpty() ? Text::tr("（未设置）") : protonPath));
    }

    // 阶段二：游戏安装。只做快速检查，完整校验由 Verify 模块负责。
    const QString gameDirectory = absolutePath(request.gameDirectory);
    if (gameDirectory.isEmpty() || !QFileInfo(gameDirectory).isDir()) {
        return PlanResult::failure(Text::tr("安装"), Text::tr("游戏目录不存在：") +
                                              (request.gameDirectory.isEmpty() ? Text::tr("（未设置）") : gameDirectory));
    }
    const QString executable = absolutePath(gameDirectory + "/" + game->executableFor(request.region));
    if (!QFileInfo(executable).isFile()) {
        return PlanResult::failure(
            Text::tr("安装"), Text::tr("%1（%2）缺少可执行文件：%3")
                        .arg(game->displayName, regionDisplayName(request.region), executable));
    }

    // 阶段三：前缀。
    const QString prefix = absolutePath(request.winePrefix);
    if (prefix.isEmpty()) return PlanResult::failure(Text::tr("前缀"), Text::tr("未设置 Wine 前缀目录"));

    LaunchPlan plan;
    plan.gameExecutable = executable;
    plan.workingDirectory = QFileInfo(executable).absolutePath();

    // 阶段四：环境变量。UMU 从 PROTONPATH 找 Proton，从 WINEPREFIX 找前缀。
    // GAMEID 决定 UMU 的运行时与游戏配置；星铁首版不设置，实测走 umu-default。
    plan.setEnv.insert("WINEPREFIX", prefix);
    plan.setEnv.insert("PROTONPATH", protonPath);
    if (!game->gameId.isEmpty()) plan.setEnv.insert("GAMEID", game->gameId);
    for (auto it = request.extraEnv.cbegin(); it != request.extraEnv.cend(); ++it) {
        plan.setEnv.insert(it.key(), it.value());
    }
    configureShaderCache(plan, request);
    // 复用已下载的运行时与缓存。
    const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    if (!dataHome.isEmpty()) plan.setEnv.insert("XDG_DATA_HOME", dataHome);
    const QString cacheHome = qEnvironmentVariable("XDG_CACHE_HOME");
    if (!cacheHome.isEmpty()) plan.setEnv.insert("XDG_CACHE_HOME", cacheHome);

    // 阶段五：网络。直连必须真正清掉继承的代理，否则应用层代理仍然生效。
    switch (request.proxyMode) {
        case ProxyMode::Inherit:
            plan.notes << Text::tr("代理：继承环境代理");
            break;
        case ProxyMode::Direct:
            plan.unsetEnv = proxyVariableNames();
            plan.notes << Text::tr("代理：直连（已清除继承的代理变量）");
            break;
        case ProxyMode::Custom: {
            if (request.proxyUrl.trimmed().isEmpty()) {
                return PlanResult::failure(Text::tr("网络"), Text::tr("代理模式为自定义，但没有提供代理地址"));
            }
            plan.setEnv.insert("HTTPS_PROXY", request.proxyUrl);
            plan.setEnv.insert("HTTP_PROXY", request.proxyUrl);
            plan.setEnv.insert("ALL_PROXY", request.proxyUrl);
            // 很多程序（包括 libcurl 的 http 场景）只读小写变量。
            plan.setEnv.insert("https_proxy", request.proxyUrl);
            plan.setEnv.insert("http_proxy", request.proxyUrl);
            plan.setEnv.insert("all_proxy", request.proxyUrl);
            plan.notes << Text::tr("代理：自定义（地址与凭据不写入日志）");
            break;
        }
    }

    // 阶段六：命令行。可执行文件用绝对路径，参数以数组传递，不经过 shell。
    if (request.gamescope) {
        const QString gamescope = QStandardPaths::findExecutable("gamescope");
        if (gamescope.isEmpty()) {
            return PlanResult::failure(Text::tr("组件"), Text::tr("已启用 Gamescope，但系统中找不到 gamescope 命令"));
        }
        plan.program = gamescope;
        plan.args = request.gamescopeArgs;
        if (!plan.args.isEmpty() && plan.args.last() == "--") plan.args.removeLast();
        if (!plan.args.contains("-f") && !plan.args.contains("--fullscreen")) plan.args << "-f";
        if (!plan.args.contains("--force-grab-cursor")) plan.args << "--force-grab-cursor";
        plan.args << "--" << umuRun << executable;
        plan.args << request.gameArgs;
        plan.notes << Text::tr("Gamescope 全屏 · 已请求锁定鼠标");
    } else {
        plan.program = umuRun;
        plan.args << executable << request.gameArgs;
    }
    return PlanResult::success(std::move(plan));
}

PlanResult buildLaunchPlan(const Settings& settings, const GameDescriptor& game, Region region, QSize screenSize) {
    const RegionConfig regionConfig = settings.regionConfig(game, region);
    const GameConfig* gameConfig = settings.findGameConfig(game.id);

    LaunchRequest request;
    request.gameId = game.id;
    request.shaderCacheGiB = settings.shaderCacheGiB;
    request.region = region;
    request.gameDirectory = regionConfig.installDir;
    request.umuPath = resolvedUmuPath(settings, game);
    request.protonPath = resolvedProtonPath(settings, game);
    request.winePrefix = regionConfig.winePrefix.isEmpty() ? paths::defaultPrefix(game.id, region) : regionConfig.winePrefix;
    // UMU 准备 Steam Linux Runtime 时使用组件下载代理。
    request.proxyMode = settings.componentProxy.mode;
    request.proxyUrl = settings.componentProxy.url;
    if (gameConfig != nullptr) {
        request.gameArgs = gameConfig->extraArgs;
        request.extraEnv = gameConfig->environment;
        request.gamescope = gameConfig->gamescope && !QStandardPaths::findExecutable("gamescope").isEmpty();
        request.gamescopeArgs = gameConfig->gamescopeArgs;
    }
    if (request.gamescope && request.gamescopeArgs.isEmpty() && !screenSize.isEmpty()) {
        request.gamescopeArgs = {"-w", QString::number(screenSize.width()), "-h", QString::number(screenSize.height())};
    }
    return buildLaunchPlan(request);
}

QString describePlan(const LaunchPlan& plan) {
    QStringList lines;
    lines << Text::tr("工作目录: ") + plan.workingDirectory;
    QStringList command{plan.program};
    command << plan.args;
    lines << Text::tr("命令: ") + command.join(' ');
    if (!plan.setEnv.isEmpty()) {
        QStringList env;
        for (auto it = plan.setEnv.cbegin(); it != plan.setEnv.cend(); ++it) {
            const bool proxy = it.key().endsWith("PROXY", Qt::CaseInsensitive);
            env << it.key() + "=" + (proxy ? redactProxyUrl(it.value()) : it.value());
        }
        lines << Text::tr("环境变量: ") + env.join('\n');
    }
    if (!plan.unsetEnv.isEmpty()) lines << Text::tr("清除环境变量: ") + plan.unsetEnv.join(' ');
    for (const auto& note : plan.notes) lines << Text::tr("备注: ") + note;
    return lines.join('\n') + "\n";
}

}  // namespace quaybolt
