// 栈跃（Quaybolt）命令行工具：解析启动链、打印计划、启动或校验。
// 与图形界面共用同一套核心逻辑，便于在没有界面时排查问题。

#include <QDirIterator>
#include <QRegularExpression>
#include <QFile>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>
#include <QUrl>
#include <QThread>
#include <QTimer>

#include <csignal>

#include "Catalog.h"
#include "ComponentRegistry.h"
#include "Download.h"
#include "GameDirectoryLock.h"
#include "GameDownload.h"
#include "GameProcess.h"
#include "Launch.h"
#include "WinePrefix.h"
#include "Paths.h"
#include "Settings.h"
#include "Language.h"
#include "Verify.h"
#include "VersionQuery.h"
#include "VoicePacks.h"

using namespace quaybolt;

namespace {

volatile std::sig_atomic_t g_stop = 0;
void onSignal(int) { g_stop = 1; }
volatile std::sig_atomic_t g_paused = 0;
void onTransferSignal(int signal) { g_paused = signal == SIGUSR1; }

QTextStream& out() {
    static QTextStream stream(stdout);
    return stream;
}
QTextStream& err() {
    static QTextStream stream(stderr);
    return stream;
}

int usage(int code = 0) {
    out() << "用法: quaybolt-cli --game <id> --region <china|global> [选项]\n\n"
             "  --dir <path>          区服游戏目录（可执行文件所在目录）\n"
             "  --umu <path>          umu-run 可执行文件\n"
             "  --proton <path>       DW-Proton 版本目录\n"
             "  --prefix <path>       旧 Wine 前缀（仅用于首次迁移）\n"
             "  --proxy <mode>        inherit（默认）、direct、custom\n"
             "  --proxy-url <url>     custom 模式的代理地址\n"
             "  --gamescope           用 Gamescope 全屏启动并锁定鼠标\n"
             "  --clean-parts         清理 --dir 内的栈跃断点文件（可用 --dry-run 预览）\n"
             "  --verify-official     联网只读校验游戏和已识别语音包\n"
             "  --verify [清单路径]   只读校验，默认用游戏目录内的 pkg_version\n"
             "  --dry-run             预览启动、下载或清理计划\n"
             "  --log <path>          启动日志文件\n"
             "  --install-component <umu|proton>  安装组件（配合 --url 或 --from-file）\n"
             "  --url <地址>          组件下载地址\n"
             "  --from-file <路径>    从本地压缩包安装\n"
             "  --sha256 <hex>        发布包校验值（自定义下载必填）\n"
             "  --version <版本>      安装后的版本目录名\n"
             "  --install-recommended <umu|proton>  安装固定清单中的官方版本\n"
             "  --check-version       查询官方版本并与本地比对\n"
             "  --limit-kib N         游戏分块总限速 KiB/s（0 不限速）\n"
             "  --predownload         缓存即将发布的补丁，支持 --dry-run\n"
             "  --download-game       下载或修复游戏本体（官方 Sophon 分块）\n"
             "  --voice <zh-cn|en-us|ja-jp|ko-kr>  下载对应语音包\n"
             "  --jobs <n>            下载并发数 1 到 256，默认 24\n"
             "  -- 启动参数...        传给游戏的参数\n";
    return code;
}

int cleanDownloadParts(const QString& dir, bool dryRun) {
    GameDirectoryLock lock;
    QString error;
    const QString root = QDir(dir).canonicalPath();
    if (!lock.acquire(root, dryRun ? GameDirectoryLock::Mode::Read : GameDirectoryLock::Mode::Exclusive, &error)) {
        err() << error << "\n";
        return 1;
    }
    const QRegularExpression name(R"(\A\.quaybolt-[a-f0-9]{64}\.part\z)");
    QDirIterator files(root, {".quaybolt-*.part"}, QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    int count = 0;
    int failures = 0;
    while (files.hasNext()) {
        const QString path = files.next();
        if (!name.match(files.fileName()).hasMatch() || files.fileInfo().canonicalFilePath() != path) continue;
        out() << path << "\n";
        if (dryRun || QFile::remove(path)) ++count;
        else ++failures;
    }
    out() << (dryRun ? "可清理" : "已清理") << " " << count << " 个断点文件，失败 " << failures << "\n";
    return failures ? 1 : 0;
}

int runComponentInstall(ComponentKind kind, const QString& archive, const QString& sha256,
                        const QString& version) {
    auto settings = Settings::load();
    if (settings.recoveryRequired) {
        err() << "请先在设置中恢复配置，再安装组件\n";
        return 1;
    }
    ComponentInstaller installer(kind, archive, sha256, version,
        kind == ComponentKind::Umu ? settings.umu.installRoot : settings.proton.installRoot);
    InstallResult installResult;
    QObject::connect(&installer, &ComponentInstaller::progress, [](const QString& stage, int percent) {
        out() << stage << " " << percent << "%\n";
    });
    QObject::connect(&installer, &ComponentInstaller::finished,
                     [&](const InstallResult& result) { installResult = result; });
    installer.run();
    if (!installResult.ok) {
        err() << "安装失败：" << installResult.error << "\n";
        return 1;
    }
    registerInstall(componentConfig(settings, kind), kind, installResult);
    QString error;
    if (!settings.save(&error)) {
        err() << "组件已安装，登记失败：" << error << "\n";
        return 1;
    }
    out() << "已安装 " << componentKindDisplayName(kind) << " " << installResult.version << " 到 "
          << installResult.installedPath << "\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("quaybolt");

    const QStringList args = QCoreApplication::arguments();
    if (args.contains("-h") || args.contains("--help")) return usage();

    QString gameId, regionText, dir, umu, proton, prefix, proxyText, proxyUrl, logPath;
    QString verifyManifest;
    QString installComponent, installUrl, installFile, installSha, installVersion;
    QString installRecommended;
    bool checkVersion = false;
    bool downloadGame = false;
    bool preload = false;
    bool cleanParts = false;
    int jobs = 24;
    int rateKiB = -1;
    QString voiceCategory;
    bool dryRun = false;
    bool gamescope = false;
    bool verify = false;
    bool official = false;
    QStringList gameArgs;

    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args[i];
        auto value = [&](QString& target) {
            if (i + 1 >= args.size()) return false;
            // 下一个 token 是另一个选项时视为缺值，避免把 --region 当成 --game 的值。
            if (args[i + 1].startsWith("--")) return false;
            target = args[++i];
            return true;
        };
        if (arg == "--game") {
            if (!value(gameId)) return usage(2);
        } else if (arg == "--region") {
            if (!value(regionText)) return usage(2);
        } else if (arg == "--dir") {
            if (!value(dir)) return usage(2);
        } else if (arg == "--umu") {
            if (!value(umu)) return usage(2);
        } else if (arg == "--proton") {
            if (!value(proton)) return usage(2);
        } else if (arg == "--prefix") {
            if (!value(prefix)) return usage(2);
        } else if (arg == "--proxy") {
            if (!value(proxyText)) return usage(2);
        } else if (arg == "--proxy-url") {
            if (!value(proxyUrl)) return usage(2);
        } else if (arg == "--log") {
            if (!value(logPath)) return usage(2);
        } else if (arg == "--gamescope") {
            gamescope = true;
        } else if (arg == "--dry-run") {
            dryRun = true;
        } else if (arg == "--install-recommended") {
            if (!value(installRecommended)) return usage(2);
        } else if (arg == "--check-version") {
            checkVersion = true;
        } else if (arg == "--clean-parts") {
            cleanParts = true;
        } else if (arg == "--predownload") {
            preload = true;
        } else if (arg == "--download-game") {
            downloadGame = true;
        } else if (arg == "--voice") {
            if (!value(voiceCategory)) return usage(2);
        } else if (arg == "--limit-kib") {
            QString rate;
            bool ok = false;
            if (!value(rate)) return usage(2);
            rateKiB = rate.toInt(&ok);
            if (!ok || rateKiB < 0 || rateKiB > 1048576) return usage(2);
        } else if (arg == "--jobs") {
            QString valueText;
            if (!value(valueText)) return usage(2);
            bool ok = false;
            jobs = valueText.toInt(&ok);
            if (!ok || jobs <= 0 || jobs > 256) {
                err() << "并发数必须在 1 到 256 之间\n";
                return 2;
            }
        } else if (arg == "--install-component") {
            if (!value(installComponent)) return usage(2);
        } else if (arg == "--url") {
            if (!value(installUrl)) return usage(2);
        } else if (arg == "--from-file") {
            if (!value(installFile)) return usage(2);
        } else if (arg == "--sha256") {
            if (!value(installSha)) return usage(2);
        } else if (arg == "--version") {
            if (!value(installVersion)) return usage(2);
        } else if (arg == "--verify-official") {
            official = true;
        } else if (arg == "--verify") {
            verify = true;
            if (i + 1 < args.size() && !args[i + 1].startsWith("--")) verifyManifest = args[++i];
        } else if (arg == "--") {
            gameArgs = args.mid(i + 1);
            break;
        } else {
            err() << "未知参数：" << arg << "\n";
            return 2;
        }
    }

    const int actions = verify + official + cleanParts + downloadGame + preload + checkVersion +
                        !installComponent.isEmpty() + !installRecommended.isEmpty();
    if ((rateKiB >= 0 && !downloadGame && !preload) || actions > 1 ||
        (dryRun && actions && !downloadGame && !preload && !cleanParts) || (!voiceCategory.isEmpty() && !downloadGame))
        return usage(2);
    if (proxyText == "custom" && proxyUrl.trimmed().isEmpty()) return usage(2);
    if (!proxyText.isEmpty() && !parseProxyMode(proxyText).has_value()) {
        err() << "未知代理模式：" << proxyText << "（可用 inherit、direct、custom）\n";
        return 2;
    }
    if (!installComponent.isEmpty() && !installUrl.isEmpty() && (installSha.isEmpty() || !installFile.isEmpty())) {
        err() << "自定义下载需要 --sha256，--url 与 --from-file 不能同时使用\n";
        return 2;
    }
    if (!installComponent.isEmpty() && installComponent != "umu" && installComponent != "proton") {
        err() << "未知组件：" << installComponent << "（可用 umu、proton）\n";
        return 2;
    }
    if (!installRecommended.isEmpty() && installRecommended != "umu" && installRecommended != "proton") {
        err() << "未知组件：" << installRecommended << "（可用 umu、proton）\n";
        return 2;
    }

    if (!installRecommended.isEmpty()) {
        const ComponentKind kind = installRecommended == "proton" ? ComponentKind::Proton : ComponentKind::Umu;
        const ComponentRelease* release = recommendedRelease(kind);
        if (release == nullptr) {
            err() << "没有该组件的固定版本\n";
            return 2;
        }
        const QString name = QUrl(release->url).fileName();
        const QString dest = paths::downloadsDir() + "/" + name;
        ProxySetting proxySetting;
        if (!proxyText.isEmpty()) {
            proxySetting.mode = parseProxyMode(proxyText).value_or(ProxyMode::Inherit);
            proxySetting.url = proxyUrl;
        }
        Downloader downloader(release->url, dest, proxySetting, release->sha256);
        DownloadResult downloadResult;
        QObject::connect(&downloader, &Downloader::progress, [](qint64 received, qint64 total) {
            out() << "\r下载 " << received / (1024 * 1024) << "/" << total / (1024 * 1024) << " MiB" << Qt::flush;
        });
        QObject::connect(&downloader, &Downloader::finished,
                         [&](const DownloadResult& result) { downloadResult = result; });
        downloader.run();
        out() << "\n";
        if (!downloadResult.ok) {
            err() << downloadResult.error << "\n";
            return 1;
        }
        return runComponentInstall(kind, downloadResult.path, release->sha256, release->version);
    }

    if (!installComponent.isEmpty()) {
        const ComponentKind kind =
            installComponent == "proton" ? ComponentKind::Proton : ComponentKind::Umu;
        QString archive = installFile;
        if (archive.isEmpty()) {
            if (installUrl.isEmpty()) {
                err() << "请提供 --url 或 --from-file\n";
                return 2;
            }
            const QString name = QUrl(installUrl).fileName().isEmpty() ? "component.tar.gz" : QUrl(installUrl).fileName();
            const QString dest = paths::downloadsDir() + "/" + name;
            ProxySetting proxySetting;
            if (!proxyText.isEmpty()) {
                proxySetting.mode = parseProxyMode(proxyText).value_or(ProxyMode::Inherit);
                proxySetting.url = proxyUrl;
            }
            Downloader downloader(installUrl, dest, proxySetting, installSha);
            DownloadResult downloadResult;
            bool done = false;
            QObject::connect(&downloader, &Downloader::progress, [](qint64 received, qint64 total) {
                out() << "\r下载 " << received / (1024 * 1024) << "/" << total / (1024 * 1024) << " MiB"
                      << Qt::flush;
            });
            QObject::connect(&downloader, &Downloader::finished, [&](const DownloadResult& result) {
                downloadResult = result;
                done = true;
            });
            downloader.run();
            out() << "\n";
            if (!done || !downloadResult.ok) {
                err() << downloadResult.error << "\n";
                return 1;
            }
            archive = downloadResult.path;
        }
        return runComponentInstall(kind, archive, installSha, installVersion);
    }

    if (cleanParts) {
        if (dir.isEmpty() || !QFileInfo(dir).isDir() || QDir(dir).canonicalPath() == "/") return usage(2);
        return cleanDownloadParts(dir, dryRun);
    }
    if (gameId.isEmpty() || regionText.isEmpty()) return usage(2);

    const GameDescriptor* game = findGame(gameId);
    if (game == nullptr) {
        err() << "未知游戏 ID：" << gameId << "\n";
        return 2;
    }
    const auto region = parseRegion(regionText);
    if (!region.has_value()) {
        err() << "未知区服：" << regionText << "\n";
        return 2;
    }

    if (downloadGame || preload) {
        ProxySetting proxySetting;
        if (!proxyText.isEmpty()) {
            proxySetting.mode = parseProxyMode(proxyText).value_or(ProxyMode::Inherit);
            proxySetting.url = proxyUrl;
        }
        const QString target =
            dir.isEmpty() ? paths::libraryGameDir(paths::defaultLibraryRoot(), *game, *region) : dir;
        VersionInfo version;
        if (preload) {
            VersionQuery query(gameId, *region, target, proxySetting);
            QObject::connect(&query, &VersionQuery::finished, [&](const VersionInfo& result) { version = result; });
            query.run();
            if (!version.ok || version.upcoming.isEmpty()) {
                err() << (version.ok ? QString("当前版本没有可用的预下载") : version.error) << "\n";
                return 1;
            }
        }
        // 堆对象：线程结束时通过 deleteLater 回收，避免栈对象被 Qt 二次释放。
        auto* downloader = new GameDownloader(gameId, *region, target, proxySetting, jobs, true, dryRun,
                                              voiceCategory.isEmpty() ? "game" : voiceCategory);
        QThread thread;
        if (preload) downloader->setPatchSource(version.local, version.upcoming);
        else if (voiceCategory.isEmpty())
            downloader->setInitialVoice(voiceForLanguage(Settings::startupLanguage()));
        downloader->moveToThread(&thread);
        if (rateKiB > 0) downloader->setRateLimit(qint64(rateKiB) * 1024);
        QObject::connect(downloader, &GameDownloader::transferStats, &app,
                         [](qint64 rate, qint64 eta, bool paused) {
            if (paused) {
                out() << "\r已暂停，发送 SIGUSR2 继续    " << Qt::flush;
                return;
            }
            out() << "\r下载速度 " << rate / 1024 << " KiB/s，预计剩余 "
                  << (eta < 0 ? QString("估算中") : QString::number(eta) + " 秒") << "    " << Qt::flush;
        });
        QObject::connect(downloader, &GameDownloader::publishing, &app, [](int n, int total) {
            out() << "\r替换并复核 " << n << "/" << total << "    " << Qt::flush;
        });
        QObject::connect(&thread, &QThread::started, downloader, &GameDownloader::run);
        QObject::connect(downloader, &GameDownloader::log, &app, [&](const QString& line) {
            out() << "[下载] " << line << "\n";
            out().flush();
        });
        QObject::connect(downloader, &GameDownloader::scanning, &app, [](int checked, int total) {
            out() << "\r扫描本地文件 " << checked << "/" << total << (checked == total ? "\n" : "") << Qt::flush;
        });
        QObject::connect(downloader, &GameDownloader::planning, &app, [](int checked, int total) {
            out() << "\r核对可复用分块（文件） " << checked << "/" << total << (checked == total ? "\n" : "") << Qt::flush;
        });
        QObject::connect(downloader, &GameDownloader::patching, &app, [](int n, int total, qint64 received) {
            out() << "\r差分合成 " << n << "/" << total << "，已下载 " << received << " 字节    " << Qt::flush;
        });
        QObject::connect(downloader, &GameDownloader::progress, &app,
                         [&](qint64 done, qint64 total, int filesDone, int filesTotal, qint64 received) {
                             const double percent = total > 0 ? done * 100.0 / total : 0.0;
                             out() << "\r处理 " << filesDone << "/" << filesTotal << " 文件，"
                                   << QString::number(done / (1024.0 * 1024), 'f', 1) << "/"
                                   << QString::number(total / (1024.0 * 1024), 'f', 1) << " MiB（"
                                   << QString::number(percent, 'f', 1) << "%），已下载 " << received << " 字节" << Qt::flush;
                         });
        DownloadReport report;
        QObject::connect(downloader, &GameDownloader::finished, &app,
                         [&](const DownloadReport& value) {
                             report = value;
                             app.exit(0);
                         });
        QObject::connect(&thread, &QThread::finished, downloader, &QObject::deleteLater);

        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
        std::signal(SIGUSR1, onTransferSignal);
        std::signal(SIGUSR2, onTransferSignal);
        bool paused = false;
        QTimer cancelPoller;
        QObject::connect(&cancelPoller, &QTimer::timeout, [&] {
            if (g_stop != 0) downloader->requestCancel();
            else if (paused != bool(g_paused)) {
                paused = bool(g_paused);
                downloader->setPaused(paused);
            }
        });
        cancelPoller.start(200);
        thread.start();
        app.exec();
        thread.quit();
        thread.wait();
        out() << "\n";
        for (const auto& path : report.obsolete) out() << "[清理计划] " << path << "\n";
        for (const auto& note : report.notes) out() << "[下载] " << note << "\n";
        if (report.canceled) {
            out() << "[下载] 已取消，可再次执行继续\n";
            out().flush();
            return 1;
        }
        if (!report.ok) {
            err() << "[下载] 失败：" << report.error << "\n";
            for (const auto& failure : report.failures) err() << "  - " << failure << "\n";
            return 1;
        }
        if (dryRun) out() << "[下载] 规划完成，未写入游戏目录\n";
        else out() << "[下载] 完成，处理 " << report.filesDone << " 个文件\n";
        out().flush();
        return 0;
    }

    if (checkVersion) {
        ProxySetting proxySetting;
        if (!proxyText.isEmpty()) {
            proxySetting.mode = parseProxyMode(proxyText).value_or(ProxyMode::Inherit);
            proxySetting.url = proxyUrl;
        }
        const QString installDir =
            dir.isEmpty() ? paths::libraryGameDir(paths::defaultLibraryRoot(), *game, *region) : dir;
        VersionQuery query(gameId, *region, installDir, proxySetting);
        VersionInfo info;
        QObject::connect(&query, &VersionQuery::finished, [&](const VersionInfo& value) { info = value; });
        query.run();
        if (!info.ok) {
            err() << info.error << "\n";
            return 1;
        }
        out() << "本地版本：" << info.local << "\n最新版本：" << info.latest << "\n官方 ID：" << info.gameId
              << "\n代理：" << info.proxyNote << "\n";
        if (!info.upcoming.isEmpty())
            out() << (info.preloaded ? "已预下载：" : "可预下载：") << info.upcoming << "\n";
        return 0;
    }

    if (verify || official) {
        QThread thread;
        const QString verifyDir =
            dir.isEmpty() ? paths::libraryGameDir(paths::defaultLibraryRoot(), *game, *region) : dir;
        const QString voiceSummary = voicePackSummary(detectVoicePacks(*game, *region, verifyDir));
        Verifier verifier(verifyDir, verifyManifest, voiceSummary);
        if (official) {
            verifier.useOfficialManifest(gameId, *region,
                {parseProxyMode(proxyText).value_or(ProxyMode::Inherit), proxyUrl});
        } else {
            verifier.setLocalTarget(*game, *region);
        }
        verifier.moveToThread(&thread);
        QObject::connect(&thread, &QThread::started, &verifier, &Verifier::run);
        QObject::connect(&verifier, &Verifier::progress, [](int checked, int total, qint64 bytes, qint64 totalBytes) {
            if (total > 0) {
                out() << "\r校验中 " << checked << "/" << total << "（" << bytes / (1024 * 1024) << "/"
                      << totalBytes / (1024 * 1024) << " MiB）" << Qt::flush;
            }
        });
        QObject::connect(&verifier, &Verifier::finished, &app, [&](const VerifyReport& report) {
            out() << "\n";
            out() << "结果：" << report.statusText << "\n";
            out() << "清单：" << report.manifestSource << "（版本 " << report.version << "）\n";
            if (!report.error.isEmpty()) out() << "原因：" << report.error << "\n";
            out() << "文件 " << report.checked << "/" << report.total << "，缺失 " << report.missing << "，大小不符 "
                  << report.sizeMismatch << "，哈希不符 " << report.hashMismatch << "，无法读取 " << report.unreadable
                  << "\n";
            for (const auto& issue : report.issues.mid(0, 20)) {
                out() << "  - [" << static_cast<int>(issue.kind) << "] " << issue.path << "\n";
            }
            if (report.issuesTruncated > 0) out() << "  …另有 " << report.issuesTruncated << " 条\n";
            for (const auto& note : report.notes) out() << "备注：" << note << "\n";
            app.exit(report.status == VerifyReport::Status::Passed ? 0 : 1);
        });
        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
        QTimer cancelPoller;
        QObject::connect(&cancelPoller, &QTimer::timeout, [&] {
            if (g_stop) verifier.requestCancel();
        });
        cancelPoller.start(100);
        thread.start();
        const int code = app.exec();
        thread.quit();
        thread.wait();
        return code;
    }

    const auto proxyMode = proxyText.isEmpty() ? ProxyMode::Inherit : parseProxyMode(proxyText);
    if (!proxyMode.has_value()) {
        err() << "未知代理模式：" << proxyText << "\n";
        return 2;
    }

    LaunchRequest request;
    request.gameId = gameId;
    const auto launchSettings = Settings::load();
    request.shaderCacheGiB = launchSettings.shaderCacheGiB;
    request.region = *region;
    request.gameDirectory = dir.isEmpty() ? paths::libraryGameDir(paths::defaultLibraryRoot(), *game, *region) : dir;
    request.umuPath = umu;
    request.protonPath = proton;
    request.gameArgs = gameArgs;
    request.proxyMode = *proxyMode;
    request.proxyUrl = proxyUrl;
    request.gamescope = gamescope;

    const PlanResult result = buildLaunchPlan(request);
    if (!result.ok) {
        err() << "[quaybolt] 启动准备失败（" << result.errorStage << "）：" << result.errorMessage << "\n";
        return 1;
    }

    out() << "[quaybolt] " << game->displayName << "（" << regionDisplayName(*region) << "）\n";
    out() << describePlan(result.plan);

    if (dryRun) {
        out() << "[quaybolt] --dry-run：未启动。\n";
        return 0;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    const auto legacy = prefix.isEmpty() ? launchSettings.regionConfig(*game, *region).legacyPrefix : prefix;
    const auto prefixError = prepareWinePrefix(*game, *region, legacy);
    if (!prefixError.isEmpty()) {
        err() << prefixError << "\n";
        return 1;
    }

    GameProcess process;
    QObject::connect(&process, &GameProcess::logLine, [](const QString& line) { out() << line << "\n"; });
    QObject::connect(&process, &GameProcess::stateChanged, [](GameProcess::State state) {
        out() << "[quaybolt] 状态：" << GameProcess::stateText(state) << "\n";
    });
    QObject::connect(&process, &GameProcess::finished, &app,
                     [&](GameProcess::State state, int exitCode, const QString& summary) {
                         out() << "[quaybolt] " << summary << "\n";
                         app.exit(state == GameProcess::State::Stopped ? exitCode : 1);
                     });

    QString error;
    if (!process.start(result.plan, logPath, &error)) {
        err() << "[quaybolt] " << error << "\n";
        return 1;
    }

    QTimer signalPoller;
    QObject::connect(&signalPoller, &QTimer::timeout, [&] {
        if (g_stop != 0 && process.isActive()) process.stop();
    });
    signalPoller.start(200);

    return app.exec();
}
