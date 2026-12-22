// 自测：不依赖界面，覆盖配置读写、路径规则、启动计划与只读校验的关键分支。
// 运行：./build/quaybolt-selftest

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextStream>

#include "Catalog.h"
#include "Components.h"
#include "Launch.h"
#include "WinePrefix.h"
#include <unistd.h>
#include "Library.h"
#include "VoicePacks.h"
#include "Sophon.h"
#include "GameDownload.h"
#include "GameDirectoryLock.h"
#include "Download.h"
#include <QUrl>

#include <zstd.h>
#include "Paths.h"
#include "Settings.h"
#include "Verify.h"

using namespace quaybolt;

namespace {

int g_failures = 0;
int g_checks = 0;

QTextStream& out() {
    static QTextStream stream(stdout);
    return stream;
}

void expect(bool condition, const QString& name) {
    ++g_checks;
    if (!condition) ++g_failures;
    out() << (condition ? "  PASS  " : "  FAIL  ") << name << "\n";
}

QString writeFile(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return {};
    file.write(content);
    file.close();
    return path;
}

QString md5Of(const QByteArray& content) {
    return QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Md5).toHex());
}

// 生成一个带 pkg_version 与 .version 的最小游戏目录。
QString makeGameDir(const QTemporaryDir& dir, QByteArray* fileA, QByteArray* fileB) {
    const QString root = dir.filePath("game");
    *fileA = QByteArray(4096, 'A');
    *fileB = QByteArray(2048, 'B');
    writeFile(root + "/a.bin", *fileA);
    writeFile(root + "/sub/b.bin", *fileB);
    writeFile(root + "/.version", "1.2.3");

    QByteArray manifest;
    manifest += R"({"remoteName":"a.bin","md5":")" + md5Of(*fileA).toUtf8() +
                R"(","fileSize":)" + QByteArray::number(fileA->size()) + "}\n";
    manifest += R"({"remoteName":"sub/b.bin","md5":")" + md5Of(*fileB).toUtf8() +
                R"(","fileSize":)" + QByteArray::number(fileB->size()) + "}\n";
    writeFile(root + "/pkg_version", manifest);
    return root;
}

VerifyReport verify(const QString& gameDir) {
    Verifier verifier(gameDir, {});
    VerifyReport captured;
    QObject::connect(&verifier, &Verifier::finished, [&](const VerifyReport& report) { captured = report; });
    verifier.run();
    return captured;
}

void testPaths() {
    out() << "路径规则\n";
    expect(paths::normalizeLibraryRoot("/tmp/x/games") == "/tmp/x/games", "选中 games 本身不再嵌套");
    expect(paths::normalizeLibraryRoot("/tmp/x") == "/tmp/x/games", "普通目录补一层 games");
    expect(paths::defaultPrefix("genshin", Region::China).endsWith("/prefixes/Genshin_Impact/china"), "默认前缀命名");
}

void testRedaction() {
    out() << "代理打码\n";
    expect(redactProxyUrl("http://user:pass@127.0.0.1:7890") == "http://***@127.0.0.1:7890", "带凭据的地址被打码");
    expect(redactProxyUrl("http://127.0.0.1:7890") == "http://127.0.0.1:7890", "无凭据的地址保持原样");
    expect(redactProxyUrl("socks5h://u@h:1") == "socks5h://***@h:1", "socks 协议同样打码");
}

void testSettings() {
    out() << "配置读写\n";
    QTemporaryDir dir;
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());

    Settings settings = makeDefaultSettings();
    settings.libraryRoot = "/tmp/lib";
    settings.umu.path = "/opt/umu-run";
    settings.umu.installRoot = "/custom/umu";
    settings.umu.version = "1.4.4";
    settings.proton.path = "/opt/proton";
    settings.proton.version = "11.0-18";
    settings.gameProxy.mode = ProxyMode::Custom;
    settings.gameProxy.url = "http://127.0.0.1:7890";
    settings.componentProxy.mode = ProxyMode::Direct;
    settings.game("genshin").region = Region::Global;
    settings.game("genshin").regions["global"].installDir = "/games/genshin/global";
    settings.game("hsr").extraArgs = {"-dx11"};
    settings.game("hsr").environment = {{"FOO", "bar"}};

    QString error;
    expect(settings.save(&error), "保存配置 " + error);
    Settings loaded = Settings::load();
    expect(loaded.libraryRoot == "/tmp/lib", "库目录往返一致");
    expect(loaded.umu.installRoot == "/custom/umu", "组件安装目录可保存");
    expect(loaded.umu.path == "/opt/umu-run" && loaded.umu.version == "1.4.4", "UMU 路径与版本往返一致");
    expect(loaded.gameProxy.mode == ProxyMode::Custom && loaded.gameProxy.url == "http://127.0.0.1:7890",
           "游戏代理往返一致");
    expect(loaded.componentProxy.mode == ProxyMode::Direct, "组件代理往返一致");
    expect(loaded.game("genshin").region == Region::Global, "区服选择往返一致");
    expect(loaded.game("genshin").regions["global"].installDir == "/games/genshin/global", "区服路径往返一致");
    expect(loaded.game("hsr").extraArgs == QStringList{"-dx11"}, "启动参数往返一致");
    expect(loaded.game("hsr").environment.value("FOO") == "bar", "环境变量往返一致");

    writeFile(paths::configFile(), "{}");
    expect(Settings::load().shaderCacheGiB == 10, "旧配置默认每个区服 10 GiB");
    writeFile(paths::configFile(), R"({"shaderCacheGiB":0})");
    expect(Settings::load().shaderCacheGiB == 0, "允许恢复系统缓存策略");
    writeFile(paths::configFile(), R"({"shaderCacheGiB":-1})");
    expect(Settings::load().recoveryRequired, "拒绝负缓存容量");

    // 损坏的配置不应崩溃，且要给出提示。
    writeFile(paths::configFile(), "{ not json");
    QString warning;
    const Settings fallback = Settings::load(&warning);
    expect(!warning.isEmpty(), "损坏配置给出提示");
    expect(!fallback.save(&error), "损坏配置禁止自动写回");
    writeFile(paths::configFile(), R"({"games":{"hsr":{"args":["-name",123]}}})");
    expect(Settings::load().recoveryRequired, "嵌套字段类型错误时禁止写回");
    expect(fallback.libraryRoot == paths::defaultLibraryRoot(), "损坏配置回退到默认值");
    qunsetenv("QUAYBOLT_DATA_HOME");
}

void testWinePrefix() {
    QTemporaryDir dir;
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());
    const auto& game = *findGame("genshin");
    const auto source = dir.filePath("old");
    const auto target = paths::defaultPrefix(game.id, Region::China);
    const auto other = paths::defaultPrefix(game.id, Region::Global);
    auto settings = makeDefaultSettings();
    settings.game(game.id).regions["china"].winePrefix = source;
    expect(settings.save(), "写入旧版前缀配置");
    auto loaded = Settings::load();
    const auto config = loaded.regionConfig(game, Region::China);
    expect(config.winePrefix == target && config.legacyPrefix == source &&
           loaded.save() && Settings::load().regionConfig(game, Region::China).legacyPrefix == source,
           "旧路径仅保留为迁移来源，保存后仍可迁移");
    expect(!QFileInfo::exists(target), "读取配置不会创建前缀");
    writeFile(source + "/user.reg", "old");
    writeFile(source + "/system.reg", "registry");
    writeFile(source + "/drive_c/test", "original");
    expect(::symlink(".", QFile::encodeName(source + "/pfx").constData()) == 0, "创建 pfx 链接");
    expect(::symlink("/", QFile::encodeName(source + "/z:").constData()) == 0, "创建 Wine Z 盘链接");
    QFile::link(source + "/drive_c", source + "/c:");
    writeFile(dir.filePath("external"), "data");
    expect(::symlink("../external", QFile::encodeName(source + "/external").constData()) == 0, "创建外部相对链接");
    expect(prepareWinePrefix(game, Region::China, source).isEmpty() &&
           QFileInfo(target + "/external").canonicalFilePath() == dir.filePath("external") &&
           QFileInfo(target + "/pfx/user.reg").isFile() && QFileInfo(target + "/z:").isSymLink() &&
           QFileInfo(target + "/c:").symLinkTarget() == target + "/drive_c", "保留 Wine 链接与注册表");
    writeFile(target + "/drive_c/test", "new");
    expect(prepareWinePrefix(game, Region::China, source).isEmpty() &&
           QFileInfo(target + "/drive_c/test").size() == 3 &&
           QFileInfo(source + "/drive_c/test").size() == 8, "重复迁移不会覆盖已有前缀或原始数据");
    expect(!QFileInfo::exists(other) && prepareWinePrefix(game, Region::Global, source).isEmpty() &&
           QFileInfo(other + "/drive_c/test").size() == 8, "分区服独立迁移");
    const auto& hsr = *findGame("hsr");
    const auto flat = paths::flatPrefix(hsr.id, Region::Global);
    writeFile(flat + "/user.reg", "old");
    writeFile(flat + "/system.reg", "registry");
    writeFile(flat + "/drive_c/data", "data");
    const auto migrated = Settings::load().regionConfig(hsr, Region::Global);
    expect(migrated.winePrefix.endsWith("/prefixes/Honkai_Star_Rail/global") &&
           migrated.legacyPrefix == flat && prepareWinePrefix(hsr, Region::Global, flat).isEmpty() &&
           QFileInfo::exists(migrated.winePrefix + "/drive_c/data"), "兼容扁平目录并按游戏名和区服迁移");
    const auto blocked = paths::defaultPrefix(hsr.id, Region::China);
    writeFile(blocked + "/keep", "keep");
    expect(!prepareWinePrefix(hsr, Region::China, source).isEmpty() &&
           QFileInfo::exists(blocked + "/keep"), "保留目标中的未知文件");
    expect(prepareWinePrefix(hsr, Region::China, dir.filePath("missing")).isEmpty(),
           "没有旧前缀时可直接由 UMU 初始化");
    qunsetenv("QUAYBOLT_DATA_HOME");
}

void testLaunchPlan() {
    out() << "启动计划\n";
    LaunchRequest request;
    request.gameId = "genshin";
    request.region = Region::China;
    request.gameDirectory = "/tmp/nonexistent";
    request.umuPath = "/tmp/nonexistent/umu-run";
    request.protonPath = "/tmp";
    PlanResult result = buildLaunchPlan(request);
    expect(!result.ok && result.errorStage == "组件", "缺少 UMU 时报告组件阶段失败");

    QTemporaryDir dir;
    request.protonPath = dir.path();
    const auto protonEntry = writeFile(dir.filePath("proton"), "#!/bin/sh\n");
    request.umuPath = "/bin/sh";
    expect(buildLaunchPlan(request).errorStage == "组件", "拒绝没有执行权限的 Proton");
    QFile::setPermissions(protonEntry, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    request.gameDirectory = "/tmp";
    result = buildLaunchPlan(request);
    expect(!result.ok && result.errorStage == "安装" && result.errorMessage.contains("YuanShen.exe"),
           "缺少可执行文件时报告安装阶段失败");

    request.proxyMode = ProxyMode::Direct;
    request.gameDirectory = QDir::tempPath();
    // /tmp 里不会有 YuanShen.exe，仍然失败；代理分支由 describePlan 单独验证。
    LaunchPlan plan;
    plan.setEnv.insert("HTTP_PROXY", "http://u:p@h:1");
    plan.unsetEnv = proxyVariableNames();
    const QString description = describePlan(plan);
    expect(description.contains("HTTP_PROXY=http://***@h:1"), "计划描述中的凭据被打码");
    Settings settings = makeDefaultSettings();
    settings.umu.path = "/bin/sh";
    settings.proton.path = dir.path();
    settings.componentProxy.mode = ProxyMode::Direct;
    settings.gameProxy = {ProxyMode::Custom, "http://unused.invalid"};
    settings.game("genshin").regions["china"].installDir = dir.path();
    writeFile(dir.filePath("YuanShen.exe"), "test");
    settings.game("genshin").regions["china"].winePrefix.clear();
    const auto launch = buildLaunchPlan(settings, *findGame("genshin"), Region::China);
    expect(launch.plan.setEnv.value("WINEPREFIX") == paths::defaultPrefix("genshin", Region::China),
           "空前缀按游戏与区服自动配置");
    settings.game("genshin").environment.insert("WINEPREFIX", "/tmp/external");
    settings.game("genshin").regions["china"].winePrefix = "/tmp/old";
    settings.game("genshin").environment.insert("DXVK_SHADER_CACHE_PATH", "/custom/dxvk");
    const auto custom = buildLaunchPlan(settings, *findGame("genshin"), Region::China);
    expect(custom.plan.setEnv.value("WINEPREFIX") == paths::defaultPrefix("genshin", Region::China),
           "高级环境变量和旧版前缀均不能覆盖托管目录");
    expect(custom.plan.setEnv.value("DXVK_SHADER_CACHE_PATH") == "/custom/dxvk" &&
           !custom.plan.managedCacheDirs.contains("/custom/dxvk"), "保留游戏高级设置中的缓存路径");
    settings.shaderCacheGiB = 0;
    const auto system = buildLaunchPlan(settings, *findGame("genshin"), Region::China);
    expect(system.plan.managedCacheKeys.isEmpty() && system.plan.managedCacheDirs.isEmpty(),
           "系统默认模式不接管缓存");
    ComponentConfig config;
    config.installRoot = dir.filePath("components");
    const auto kind = ComponentKind::Umu;
    const auto entry = writeFile(componentPath(kind, config.installRoot, "2.0"), "test");
    detectComponent(kind, config);
    expect(config.path.isEmpty() && !componentAvailable(kind, entry), "自动选择跳过不可执行版本");
    QFile::setPermissions(entry, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    detectComponent(kind, config);
    expect(config.path == entry && config.version == "2.0", "自动选中唯一可用版本");
    config.path = "/bin/sh";
    detectComponent(kind, config);
    expect(config.path == "/bin/sh", "保留手动选择的组件");
    expect(launch.ok && launch.plan.unsetEnv == proxyVariableNames(), "UMU 启动使用组件代理");
    expect(proxyVariableNames().size() == 8, "直连清除 8 个代理变量");
}

void testVerify() {
    out() << "只读校验\n";
    QTemporaryDir dir;
    QByteArray a;
    QByteArray b;
    const QString root = makeGameDir(dir, &a, &b);

    Verifier live(root, {});
    QStringList logs;
    QObject::connect(&live, &Verifier::log, [&](const QString& message) { logs << message; });
    bool loggedBeforeFinish = false;
    QObject::connect(&live, &Verifier::finished, [&] { loggedBeforeFinish = logs.join("").contains("a.bin"); });
    live.run();
    expect(loggedBeforeFinish, "校验完成前输出当前文件");
    VerifyReport report = verify(root);
    expect(report.status == VerifyReport::Status::Passed, "完整文件校验通过");
    expect(report.version == "1.2.3", "读取 .version");
    expect(report.checked == 2 && report.total == 2, "校验条目数正确");
    Verifier identity(root, {});
    VerifyReport target;
    QObject::connect(&identity, &Verifier::finished, [&](VerifyReport r) { target = r; });
    identity.setLocalTarget(*findGame("genshin"), Region::Global);
    identity.run();
    expect(target.status == VerifyReport::Status::Incomplete && target.error.contains("GenshinImpact.exe"),
           "选定区服的入口不在清单时拒绝通过");

    QFile::remove(root + "/sub/b.bin");
    report = verify(root);
    expect(report.status == VerifyReport::Status::Problems && report.missing == 1, "缺文件被识别");
    expect(report.issues.first().path == "sub/b.bin", "缺文件路径正确");

    writeFile(root + "/sub/b.bin", b);  // 恢复
    QByteArray corrupted = a;
    corrupted[0] = 'Z';
    writeFile(root + "/a.bin", corrupted);
    report = verify(root);
    expect(report.status == VerifyReport::Status::Problems && report.hashMismatch == 1, "同长度内容被改为哈希不符");
    expect(report.issues.first().actualHash != report.issues.first().expectedHash, "报告实际与期望哈希");

    writeFile(root + "/a.bin", a.left(a.size() / 2));
    report = verify(root);
    expect(report.status == VerifyReport::Status::Problems && report.sizeMismatch == 1, "截断文件被识别为大小不符");

    writeFile(root + "/a.bin", a);
    QFile::remove(root + "/pkg_version");
    report = verify(root);
    expect(report.status == VerifyReport::Status::Incomplete && !report.error.isEmpty(), "缺少清单时无法完整校验");

    // 自定义 JSON 清单
    const QString manifestPath = dir.filePath("manifest.json");
    writeFile(manifestPath,
              R"({"version":"1.2.3","files":[{"path":"a.bin","size":4096,"md5":")" + md5Of(a).toUtf8() + R"("}]})");
    Verifier manifestVerifier(root, manifestPath);
    VerifyReport captured;
    QObject::connect(&manifestVerifier, &Verifier::finished,
                     [&](const VerifyReport& r) { captured = r; });
    manifestVerifier.run();
    expect(captured.status == VerifyReport::Status::Passed, "自定义 JSON 清单可用");
    expect(captured.version == "1.2.3", "自定义清单版本被读取");
    writeFile(root + "/.version", "9.9");
    manifestVerifier.run();
    expect(captured.status == VerifyReport::Status::Incomplete, "自定义清单版本不匹配");
    writeFile(root + "/.version", "1.2.3");
    const QByteArray good = R"({"remoteName":"a.bin","fileSize":4096,"md5":")" + md5Of(a).toUtf8() + "\"}\n";
    writeFile(root + "/pkg_version", good + R"({"remoteName":"b"})");
    expect(verify(root).status == VerifyReport::Status::Incomplete, "不忽略缺少大小的条目");
    writeFile(root + "/pkg_version", good + good);
    expect(verify(root).status == VerifyReport::Status::Incomplete, "拒绝重复条目");

    // 清单条目没有哈希：只能核对大小，不能宣称通过。
    const QString noHashManifest = dir.filePath("nohash.json");
    writeFile(noHashManifest, R"({"version":"1.2.3","files":[{"path":"a.bin","size":4096,"md5":""}]})");
    Verifier noHash(root, noHashManifest);
    VerifyReport noHashReport;
    QObject::connect(&noHash, &Verifier::finished, [&](const VerifyReport& r) { noHashReport = r; });
    noHash.run();
    expect(noHashReport.status == VerifyReport::Status::Incomplete, "缺哈希时报告无法完整校验");

    // 清单里的绝对路径/穿越必须被拒绝。
    const QString badPathManifest = dir.filePath("badpath.json");
    writeFile(badPathManifest, R"({"version":"1.2.3","files":[{"path":"../escape.bin","size":11,"md5":"abcabcabcabcabcabcabcabcabcabcab"}]})");
    Verifier badPath(root, badPathManifest);
    VerifyReport badPathReport;
    QObject::connect(&badPath, &Verifier::finished, [&](const VerifyReport& r) { badPathReport = r; });
    badPath.run();
    expect(badPathReport.status == VerifyReport::Status::Problems && badPathReport.unreadable == 1,
           "非法路径被拒绝并报告");

    Verifier canceled(root, manifestPath);
    VerifyReport canceledReport;
    QObject::connect(&canceled, &Verifier::finished, [&](const VerifyReport& r) { canceledReport = r; });
    canceled.requestCancel();
    canceled.run();
    expect(canceledReport.status == VerifyReport::Status::Canceled, "取消校验被识别");
}

void testVoicePacks() {
    out() << "语音包识别\n";
    QTemporaryDir dir;
    const QString genshin = dir.filePath("genshin");
    writeFile(genshin + "/YuanShen_Data/Persistent/AudioAssets/Chinese/1001.pck", "data");
    writeFile(genshin + "/YuanShen_Data/Persistent/AudioAssets/English(US)/1002.pck", "data");
    const auto genshinPacks = detectVoicePacks(*findGame("genshin"), Region::China, genshin);
    expect(genshinPacks.size() == 2, "原神识别出两个语音包");
    writeFile(genshin + "/GenshinImpact_Data/StreamingAssets/AudioAssets/Chinese/1001.pck", "data");
    expect(detectVoicePacks(*findGame("genshin"), Region::Global, genshin).size() == 1,
           "识别国际服 StreamingAssets 中文包，隔离国服");
    expect(voicePackSummary(genshinPacks) == "中文、英语", "原神语音包名称正确");

    const QString starrail = dir.filePath("hsr");
    QDir().mkpath(starrail +
                  "/StarRail_Data/StreamingAssets/Audio/AudioPackage/Windows/DecodedBanks/Chinese(PRC)");
    expect(detectVoicePacks(*findGame("hsr"), Region::China, starrail).isEmpty(), "不将空解码缓存当成语音包");
    writeFile(starrail + "/StarRail_Data/Persistent/Audio/AudioPackage/Windows/Chinese(PRC)/External0.pck", "data");
    const auto hsrPacks = detectVoicePacks(*findGame("hsr"), Region::China, starrail);
    expect(hsrPacks.size() == 1 && hsrPacks.first().id == "zh-cn", "星铁识别中文语音包");

    expect(detectVoicePacks(*findGame("genshin"), Region::China, dir.filePath("empty")).isEmpty(),
           "没有语音目录时返回空");
    expect(voicePackSummary({}) == "未检测到", "空语音包给出未检测到");

    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());
    writeFile(genshin + "/YuanShen.exe", "exe");
    const auto extra = writeFile(genshin + "/YuanShen_Data/StreamingAssets/AudioAssets/Chinese/200.pck", "data");
    const auto keep = writeFile(genshinPacks.first().directory + "/notes.txt", "unrelated");
    const auto link = genshinPacks.first().directory + "/linked.pck";
    QFile::link(keep, link);
    const auto current = detectVoicePacks(*findGame("genshin"), Region::China, genshin).first();
    expect(current.files.size() == 2 && current.bytes == 8, "合并两处语音文件并跳过符号链接");
    auto remove = [&](VoicePack pack, bool cancel) {
        VoiceRemoval worker("genshin", Region::China, genshin, pack);
        bool ok = false;
        QObject::connect(&worker, &VoiceRemoval::progress, [&](int value) {
            if (cancel && value > 50) worker.requestCancel();
        });
        QObject::connect(&worker, &VoiceRemoval::finished, [&](bool success, const QString&) { ok = success; });
        worker.run();
        return ok;
    };
    expect(!remove(genshinPacks.first(), false), "确认后文件列表发生变化拒绝删除");
    expect(!remove(current, true) && QFile::exists(extra), "删除中取消恢复已撤下的文件");
    expect(remove(current, false) && !QFile::exists(extra) && QFile::exists(keep) && QFileInfo(link).isSymLink() &&
           voicePackSummary(detectVoicePacks(*findGame("genshin"), Region::China, genshin)) == "英语" &&
           detectVoicePacks(*findGame("genshin"), Region::Global, genshin).size() == 1,
           "只删除所选区服和语言，保留其他文件");
    qunsetenv("QUAYBOLT_DATA_HOME");
}

void testComponentSelection() {
    out() << "按游戏选择组件版本\n";
    QTemporaryDir dir;
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());
    Settings settings = makeDefaultSettings();
    settings.umu.path = "/global/umu-run";
    settings.proton.path = "/global/proton";
    expect(resolvedUmuPath(settings, *findGame("genshin")) == "/global/umu-run", "默认跟随全局 UMU");
    expect(resolvedProtonPath(settings, *findGame("genshin")) == "/global/proton", "默认跟随全局 Proton");

    settings.game("genshin").umuVersion = "1.4.4";
    settings.game("genshin").protonVersion = "11.0-18";
    expect(resolvedUmuPath(settings, *findGame("genshin")) ==
               paths::componentsDir() + "/umu/1.4.4/umu-run",
           "游戏可覆盖 UMU 版本");
    expect(resolvedProtonPath(settings, *findGame("genshin")) ==
               paths::componentsDir() + "/proton/11.0-18",
           "游戏可覆盖 Proton 版本");
    settings.umu.installRoot = "/custom/umu";
    expect(resolvedUmuPath(settings, *findGame("genshin")) == "/custom/umu/1.4.4/umu-run", "启动使用自定义组件目录");
    expect(resolvedUmuPath(settings, *findGame("hsr")) == "/global/umu-run", "其它游戏不受影响");
    qunsetenv("QUAYBOLT_DATA_HOME");
}

void testInstalledVersions() {
    out() << "已安装组件版本列表\n";
    QTemporaryDir dir;
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());
    QDir().mkpath(paths::componentsDir() + "/umu/1.4.4");
    writeFile(paths::componentsDir() + "/umu/1.4.4/umu-run", "#!/bin/sh\n");
    QDir().mkpath(paths::componentsDir() + "/umu/broken");
    QDir().mkpath(paths::componentsDir() + "/proton/11.0-18");
    writeFile(paths::componentsDir() + "/proton/11.0-18/proton", "#!/bin/sh\n");

    for (const char* path : {"/umu/1.4.4/umu-run", "/proton/11.0-18/proton"})
        QFile::setPermissions(paths::componentsDir() + path, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    writeFile(paths::componentsDir() + "/umu/broken/umu-run", "bad");
    const QStringList umu = installedVersions(ComponentKind::Umu);
    expect(umu == QStringList{"1.4.4"}, "只列出含 umu-run 的版本");
    const QStringList proton = installedVersions(ComponentKind::Proton);
    expect(proton == QStringList{"11.0-18"}, "列出含 proton 的版本");
    qunsetenv("QUAYBOLT_DATA_HOME");
}

QByteArray encodeVarint(quint64 value) {
    QByteArray out;
    while (value >= 0x80) {
        out.append(static_cast<char>((value & 0x7f) | 0x80));
        value >>= 7;
    }
    out.append(static_cast<char>(value));
    return out;
}

QByteArray fieldBytes(int number, const QByteArray& value) {
    QByteArray out = encodeVarint((static_cast<quint64>(number) << 3) | 2);
    out += encodeVarint(static_cast<quint64>(value.size()));
    out += value;
    return out;
}

QByteArray fieldVarint(int number, quint64 value) {
    QByteArray out = encodeVarint(static_cast<quint64>(number) << 3);
    out += encodeVarint(value);
    return out;
}

void testSophon() {
    out() << "Sophon 清单\n";
    // 构造一个最小清单：一个文件，两个分块。
    QByteArray chunk1 = fieldBytes(1, "chunk_a") + fieldBytes(2, "aaaabbbbccccddddeeeeffff00001111") +
                        fieldVarint(3, 0) + fieldVarint(4, 100) + fieldVarint(5, 200);
    QByteArray chunk2 = fieldBytes(1, "chunk_b") + fieldBytes(2, "11112222333344445555666677778888") +
                        fieldVarint(3, 200) + fieldVarint(4, 120) + fieldVarint(5, 240);
    QByteArray asset = fieldBytes(1, "StarRail_Data/app.info") + fieldBytes(2, chunk1) + fieldBytes(2, chunk2) +
                       fieldVarint(3, 0) + fieldVarint(4, 440) + fieldBytes(5, "abcabcabcabcabcabcabcabcabcabcab");
    QByteArray manifest = fieldBytes(1, asset);

    QString error;
    const auto assets = parseSophonManifest(manifest, &error);
    expect(assets.size() == 1, "解析出一个文件");
    expect(parseSophonManifest(manifest + fieldBytes(1, QByteArray(1, char(0x80))), &error).isEmpty(),
           "损坏的后续条目不能被静默忽略");
    expect(parseSophonManifest(manifest + QByteArray(9, char(0x80)) + char(2), &error).isEmpty(),
           "拒绝末字节溢出的 varint");
    expect(assets.first().path == "StarRail_Data/app.info", "文件名正确");
    expect(assets.first().size == 440, "文件大小正确");
    expect(assets.first().chunks.size() == 2, "分块数量正确");
    expect(assets.first().chunks[1].offset == 200 && assets.first().chunks[1].size == 120,
           "分块偏移与大小正确");

    const QByteArray payload = QByteArray("hello quaybolt") + QByteArray(4096, 'x');
    QByteArray compressed(ZSTD_compressBound(payload.size()), Qt::Uninitialized);
    const size_t written = ZSTD_compress(compressed.data(), compressed.size(), payload.constData(), payload.size(), 3);
    compressed.resize(static_cast<int>(written));
    QByteArray restored;
    expect(zstdDecompress(compressed, &restored, &error) && restored == payload, "zstd 往返一致");
    expect(zstdDecompressedSize(compressed) == payload.size(), "zstd 解压大小正确");
}

void testMisc() {
    out() << "其它\n";
    expect(guessVersionFromName("umu-launcher-1.4.4.tar.gz") == "1.4.4", "从文件名推断版本");
    expect(guessVersionFromName("dwproton-11.0-18-x86_64.tar.gz") == "11.0-18", "从 Proton 文件名推断版本");
    expect(findGame("genshin") != nullptr && findGame("nope") == nullptr, "游戏查找");
    expect(findGame("genshin")->executableFor(Region::China) == "YuanShen.exe", "原神国服可执行文件名");
    expect(findGame("genshin")->executableFor(Region::Global) == "GenshinImpact.exe", "原神国际服可执行文件名");
    expect(parseRegion("china").value_or(Region::Global) == Region::China, "区服解析");
}


namespace {

QString sha256OfFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&file);
    return QString::fromLatin1(hash.result().toHex());
}

bool makeTarGz(const QString& workDir, const QString& archive, const QStringList& entries) {
    QProcess tar;
    tar.setWorkingDirectory(workDir);
    tar.start("tar", QStringList{"-czf", archive} + entries);
    return tar.waitForFinished(30000) && tar.exitCode() == 0;
}

}  // namespace

void testLibrary() {
    out() << "游戏库结构\n";
    QTemporaryDir dir;
    Settings settings = makeDefaultSettings();
    QString error;

    expect(prepareLibrary(dir.filePath("plain"), settings, &error), "普通目录建立游戏库");
    const QString root = dir.filePath("plain") + "/games";
    expect(settings.libraryRoot == root, "根目录补 games 层");
    expect(QFileInfo(root + "/Genshin_Impact/china").isDir(), "建立原神国服目录");
    expect(QFileInfo(root + "/Genshin_Impact/global").isDir(), "建立原神国际服目录");
    expect(QFileInfo(root + "/Honkai_Star_Rail/china").isDir(), "建立星铁国服目录");
    expect(settings.regionConfig(*findGame("genshin"), Region::China).installDir ==
               root + "/Genshin_Impact/china",
           "默认安装路径指向库内区服目录");

    writeFile(root + "/Genshin_Impact/china/keep.txt", "existing");
    expect(prepareLibrary(dir.filePath("plain"), settings, &error), "重复建立不报错");
    expect(QFileInfo::exists(root + "/Genshin_Impact/china/keep.txt"), "已有文件被保留");

    Settings direct = makeDefaultSettings();
    expect(prepareLibrary(root, direct, &error), "选中 games 本身可用");
    expect(direct.libraryRoot == root, "不出现 games/games");
    expect(!QFileInfo::exists(root + "/games"), "没有嵌套 games 目录");

    const auto custom = root + "/custom/imported";
    direct.game("hsr").regions["china"].installDir = custom;
    expect(prepareLibrary(dir.filePath("new"), direct, &error) &&
           direct.game("hsr").regions["china"].installDir == custom &&
           direct.game("hsr").regions["global"].installDir == dir.filePath("new/games/Honkai_Star_Rail/global"),
           "仅迁移默认路径，保留旧库中的导入路径");

    const auto hsr = direct.libraryRoot + "/Honkai_Star_Rail/china";
    const auto genshin = direct.libraryRoot + "/Genshin_Impact/china";
    writeFile(custom + "/.version", "old");
    writeFile(hsr + "/StarRail.exe", "installed");
    writeFile(genshin + "/YuanShen.exe", "installed");
    auto& imported = direct.game("genshin").regions["china"];
    imported.installDir = dir.filePath("manual");
    writeFile(imported.installDir + "/YuanShen.exe", "installed");
    direct.game("hsr").regions["china"].language = "ja-jp";
    discoverLibraryGames(direct);
    expect(direct.game("hsr").regions["china"].installDir == hsr &&
           direct.game("hsr").regions["china"].language == "ja-jp" &&
           QFileInfo::exists(custom + "/.version"), "自动找回游戏，保留旧文件和语音设置");
    expect(direct.game("genshin").regions["china"].installDir == dir.filePath("manual"),
           "优先保留有效的导入目录");
    direct.game("hsr").regions["china"].installDir = custom;
    expect(prepareLibrary(direct.libraryRoot, direct, &error) &&
           direct.game("hsr").regions["china"].installDir == hsr, "保存同一游戏库时重新识别");
    const auto global = direct.libraryRoot + "/Genshin_Impact/global";
    direct.game("genshin").regions["global"].installDir = custom;
    writeFile(global + "/YuanShen.exe", "wrong region");
    writeFile(global + "/GenshinImpact.exe", "");
    discoverLibraryGames(direct);
    expect(direct.game("genshin").regions["global"].installDir == custom, "忽略其他区服和空文件");

    QTemporaryDir occupied;
    writeFile(occupied.filePath("lib/games/Genshin_Impact/china"), "occupied");
    Settings blocked = makeDefaultSettings();
    const QString before = blocked.libraryRoot;
    const bool ok = prepareLibrary(occupied.filePath("lib"), blocked, &error);
    expect(!ok, "目标被普通文件占用时失败");
    expect(error.contains("普通文件"), "给出占用原因");
    expect(blocked.libraryRoot == before, "失败时不修改设置");
}

void testRepair() {
    QTemporaryDir dir;
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());
    const QString root = dir.filePath("game");
    const QString source = dir.filePath("source");
    const QString target = root + "/sub/file";
    writeFile(target, "before");
    writeFile(source + "/one", "abc");
    writeFile(source + "/two", "bad");
    auto readTarget = [&] {
        QFile file(target);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    SophonAsset asset{"sub/file", 6, md5Of("abcdef"), 0,
        {{"one", md5Of("abc"), {}, 0, 3, 3}, {"two", md5Of("def"), {}, 3, 3, 3}}};
    SophonAsset empty{"new/empty", 0, md5Of(""), 0, {}};
    qint64 progress = 0;
    auto run = [&](QVector<SophonAsset> assets, bool dry = false, bool cancel = false) {
        GameDownloader worker("hsr", Region::Global, root, {}, 2, true, dry);
        DownloadReport result;
        QObject::connect(&worker, &GameDownloader::finished, [&](DownloadReport report) { result = report; });
        QObject::connect(&worker, &GameDownloader::progress, [&](qint64 done, qint64, int, int) { progress = done; });
        if (cancel) worker.requestCancel();
        worker.runWithManifest(assets, QUrl::fromLocalFile(source).toString());
        return result;
    };
    // 三个同大小旧文件，两线程处理也必须保留全部旧件到整批提交。
    QVector<SophonAsset> replacements;
    for (int i = 0; i < 3; ++i) {
        auto item = asset;
        item.path = QString("replace-%1").arg(i);
        item.size = 1048576;
        item.chunks.resize(1);
        item.chunks[0].sizeDecompressed = item.size;
        writeFile(root + "/" + item.path, QByteArray(item.size, 'x'));
        replacements.append(item);
    }
    const auto budget = run(replacements, true);
    expect(budget.ok && budget.spaceNeeded >= 3 * 1048576, "按整批替换预留空间，不预支旧文件");
    GameDirectoryLock lock;
    QString lockError;
    expect(lock.acquire(root, GameDirectoryLock::Mode::Read, &lockError) &&
           !run({asset}).ok && run({asset}, true).ok, "读锁允许规划但阻止写入");
    lock.release();
    auto large = asset;
    large.path = "large";
    large.chunks[0].size = 2 * 1024 * 1024;
    qputenv("QUAYBOLT_DOWNLOAD_LIMIT_MB", "1");
    const auto limited = run({large}, true);
    qunsetenv("QUAYBOLT_DOWNLOAD_LIMIT_MB");
    expect(limited.ok && !limited.bytesTotal && !limited.filesNeeded, "测试下载首文件也遵守限额");
    expect(run({empty}, true).ok && !QFileInfo::exists(root + "/new"), "规划不创建目录和空文件");
    writeFile(root + "/new/empty", "wrong");
    expect(run({empty}).ok && QFileInfo(root + "/new/empty").size() == 0, "修复非空的零字节目标");
    expect(run({asset}, false, true).canceled && readTarget() == "before", "取消后保留原件");
    const auto preview = run({asset}, true);
    expect(preview.ok && preview.bytesPlanned == 6 && preview.filesNeeded == 1 &&
           preview.spaceNeeded >= 6 && preview.bytesDownloaded == 0 && readTarget() == "before",
           "只读规划识别等长损坏并预留完整文件空间");
    auto withConfirmation = [&](bool accept) {
        GameDownloader worker("hsr", Region::Global, root, {}, 2, true, false);
        worker.requireConfirmation();
        QObject::connect(&worker, &GameDownloader::progress, [&](qint64 done, qint64, int, int) { progress = done; });
        DownloadReport result;
        QObject::connect(&worker, &GameDownloader::planReady, [&](const DownloadReport& plan) {
            expect(plan.bytesPlanned == (accept ? 3 : 6) && readTarget() == "before",
                   "确认前仅规划，不替换文件");
            if (accept) worker.confirmPlan();
            else worker.requestCancel();
        });
        QObject::connect(&worker, &GameDownloader::finished, [&](DownloadReport r) { result = r; });
        worker.runWithManifest({asset}, QUrl::fromLocalFile(source).toString());
        return result;
    };
    expect(withConfirmation(false).canceled &&
           QDir(root + "/sub").entryList(QDir::Hidden | QDir::Files).size() == 1,
           "取消计划不创建断点");
    expect(!run({asset}).ok && readTarget() == "before", "坏分块不覆盖原件");
    expect(run({asset}, true).bytesPlanned == 3, "断点校验通过的分块不计入计划");
    writeFile(source + "/one", "bad");
    writeFile(source + "/two", "def");
    const auto resumed = withConfirmation(true);
    expect(resumed.ok && resumed.bytesDownloaded == 3 && resumed.bytesResumed == 3 && readTarget() == "abcdef", "断点续传仅下载缺失分块");
    expect(progress == 6, "最终进度包括已校验的分块");
    expect(run({asset}).filesNeeded == 0, "完整文件无需修复");
    // 第一块的下载源仍是坏数据，只有从旧文件复用才能成功。
    for (const auto& old : {"abcXYZ", "abc", "abcXYZmore"}) {
        writeFile(target, old);
        const auto plan = run({asset}, true);
        const auto update = run({asset});
        expect(plan.bytesPlanned == 3 && plan.bytesPlanned == update.bytesDownloaded,
               "同位置旧块复用预估与实际下载量一致");
        expect(update.ok && update.bytesReused == 3 && update.bytesDownloaded == 3 &&
               update.bytesResumed == 0 && progress == 6 && readTarget() == "abcdef",
               "等长、扩展或缩短文件时仅下载变化块");
    }
    writeFile(target, "abcdefmore");
    expect(run({asset}, true).bytesPlanned == 0, "全量复用时预计下载为零");
    const auto trimmed = run({asset});
    expect(trimmed.ok && trimmed.bytesDownloaded == 0 && trimmed.bytesReused == 6 &&
           readTarget() == "abcdef", "仅删除尾部时全部分块来自旧文件");
    writeFile(target, "abcXYZ");
    writeFile(source + "/two", "bad");
    const auto failed = run({asset});
    expect(!failed.ok && failed.bytesReused == 3 && readTarget() == "abcXYZ",
           "增量更新失败保留旧文件");
    writeFile(source + "/two", "def");
    const auto retry = run({asset});
    expect(retry.ok && retry.bytesResumed == 3 && !retry.bytesReused &&
           retry.bytesDownloaded == 3 && readTarget() == "abcdef", "重试优先使用已暂存的旧分块");
    writeFile(source + "/one", "abc");
    auto unhashed = asset;
    unhashed.chunks[0].md5Decompressed.clear();
    writeFile(target, "abcXYZ");
    const auto fallback = run({unhashed});
    expect(fallback.ok && !fallback.bytesReused && fallback.bytesDownloaded == 6 &&
           readTarget() == "abcdef", "缺少分块哈希时回退到下载");
    auto invalid = asset;
    invalid.md5 = md5Of("wrong!");
    expect(!run({invalid}).ok && readTarget() == "abcdef", "整文件校验失败保留原件");
    invalid = asset;
    invalid.chunks[1].offset = INT64_MAX;
    expect(!run({invalid}).ok, "分块偏移溢出被拒绝");
    auto exe = asset;
    exe.path = "StarRail.exe";
    auto pkg = asset;
    pkg.path = "pkg_version";
    auto repair = [&](const QString& category, const QString& version, bool broken) {
        GameDownloader worker("hsr", Region::Global, root, {}, 2, true, false, category);
        DownloadReport result;
        QObject::connect(&worker, &GameDownloader::finished, [&](DownloadReport r) { result = r; });
        auto entries = QVector<SophonAsset>{exe, pkg};
        if (broken) entries[1].md5 = md5Of("wrong!");
        worker.runWithManifest(entries, QUrl::fromLocalFile(source).toString(), version);
        QFile marker(root + "/.version");
        if (!marker.open(QIODevice::ReadOnly)) return false;
        return result.ok == !broken && marker.readAll().trimmed() == "4.7.0";
    };
    writeFile(root + "/.version", "old");
    auto localManifest = [&]() {
        QFile file(root + "/pkg_version");
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    writeFile(root + "/pkg_version", "old");
    expect(repair("game", "4.7.0", false) && localManifest() == "abcdef", "完整本体修复后更新版本和本地清单");
    expect(repair("zh-cn", "4.8.0", false), "语音包不改变本体版本");
    expect(repair("game", "4.8.0", true) && localManifest() == "abcdef", "修复失败保留旧版本和本地清单");
    QFile::link(source, root + "/link");
    empty.path = "link/one";
    expect(!run({empty}).ok && QFileInfo(source + "/one").size() == 3, "拒绝经符号链接写入目录外");
    qunsetenv("QUAYBOLT_DATA_HOME");
}

void testInstaller() {
    out() << "组件安装\n";
    QTemporaryDir dir;
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());

    // UMU：压缩包根目录直接含 umu-run。
    const QString umuSrc = dir.filePath("src-umu");
    writeFile(umuSrc + "/umu/umu-run", "#!/bin/sh\necho umu\n");
    QFile::setPermissions(umuSrc + "/umu/umu-run",
                          QFile::permissions(umuSrc + "/umu/umu-run") | QFileDevice::ExeOwner);
    const QString umuArchive = dir.filePath("umu-launcher-1.4.4.tar.gz");
    expect(makeTarGz(umuSrc, umuArchive, {"umu"}), "准备 UMU 测试压缩包");
    const QString umuSha = sha256OfFile(umuArchive);

    InstallResult result;
    Downloader unverified(QUrl::fromLocalFile(umuArchive).toString(), dir.filePath("unchecked.tar"), {}, {});
    DownloadResult downloaded;
    QObject::connect(&unverified, &Downloader::finished, [&](DownloadResult r) { downloaded = r; });
    unverified.run();
    expect(!downloaded.ok && downloaded.error.contains("SHA256") && !QFileInfo::exists(dir.filePath("unchecked.tar")),
           "未提供哈希时不下载组件");
    ComponentInstaller umuInstaller(ComponentKind::Umu, umuArchive, umuSha, "1.4.4");
    QObject::connect(&umuInstaller, &ComponentInstaller::finished,
                     [&result](const InstallResult& r) { result = r; });
    umuInstaller.run();
    expect(result.ok, "UMU 安装成功 " + result.error);
    expect(QFileInfo(paths::componentsDir() + "/umu/1.4.4/umu-run").isFile(), "UMU 入口就位");

    ComponentInstaller duplicate(ComponentKind::Umu, umuArchive, umuSha, "1.4.4");
    QObject::connect(&duplicate, &ComponentInstaller::finished,
                     [&result](const InstallResult& r) { result = r; });
    duplicate.run();
    expect(!result.ok && result.error.contains("已存在"), "同版本不覆盖");

    ComponentInstaller badHash(ComponentKind::Umu, umuArchive, QString(64, 'a'), "9.9.9");
    QObject::connect(&badHash, &ComponentInstaller::finished,
                     [&result](const InstallResult& r) { result = r; });
    badHash.run();
    expect(!result.ok && result.error.contains("哈希"), "哈希不符时拒绝安装");
    expect(!QFileInfo::exists(paths::componentsDir() + "/umu/9.9.9"), "失败不留残留目录");

    // Proton：压缩包内有一层版本目录。
    const QString protonSrc = dir.filePath("src-proton");
    writeFile(protonSrc + "/dwproton-11.0-18-x86_64/proton", "#!/bin/sh\n");
    const auto brokenArchive = dir.filePath("broken.tar.gz");
    expect(makeTarGz(protonSrc, brokenArchive, {"dwproton-11.0-18-x86_64"}), "准备缺少执行权限的组件包");
    ComponentInstaller broken(ComponentKind::Proton, brokenArchive, {}, "broken");
    QObject::connect(&broken, &ComponentInstaller::finished, [&](InstallResult r) { result = r; });
    broken.run();
    expect(!result.ok && result.error.contains("执行权限"), "安装时拒绝不可执行的组件入口");
    QFile::setPermissions(protonSrc + "/dwproton-11.0-18-x86_64/proton", QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    const QString protonArchive = dir.filePath("dwproton-11.0-18-x86_64.tar.gz");
    expect(makeTarGz(protonSrc, protonArchive, {"dwproton-11.0-18-x86_64"}), "准备 Proton 测试压缩包");
    ComponentInstaller protonInstaller(ComponentKind::Proton, protonArchive, sha256OfFile(protonArchive),
                                       "11.0-18");
    QObject::connect(&protonInstaller, &ComponentInstaller::finished,
                     [&result](const InstallResult& r) { result = r; });
    protonInstaller.run();
    expect(result.ok, "Proton 安装成功 " + result.error);
    expect(QFileInfo::exists(paths::componentsDir() + "/proton/11.0-18/proton"), "Proton 入口就位");

    qunsetenv("QUAYBOLT_DATA_HOME");
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    out() << "栈跃自测\n\n";
    testPaths();
    testRedaction();
    testSettings();
    testWinePrefix();
    testLaunchPlan();
    testVerify();
    testLibrary();
    testInstaller();
    testRepair();
    testVoicePacks();
    testComponentSelection();
    testInstalledVersions();
    testSophon();
    testMisc();
    out() << "\n共 " << g_checks << " 项，失败 " << g_failures << " 项\n";
    return g_failures == 0 ? 0 : 1;
}
