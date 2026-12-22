#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>
#include <QDoubleSpinBox>
#include "TaskPanel.h"
#include "Paths.h"
#include <QTemporaryDir>
#include <QThread>

#include "GamePage.h"
#include "GamePatch.h"
#include "LibraryPage.h"
#include "MainWindow.h"

using namespace quaybolt;

static bool write(const QString& name, const QByteArray& data) {
    QFile file(name);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    qputenv("QUAYBOLT_DATA_HOME", temp.path().toUtf8());
    const auto dir = temp.filePath("game");
    if (!QDir().mkpath(dir)) return 2;
    const auto key = InstallationState::key("genshin", Region::China, dir);
    const auto other = InstallationState::key("genshin", Region::Global, dir);
    VersionInfo update;
    update.ok = true;
    update.local = "1.0";
    update.latest = "2.0";
    {
        InstallationState state;
        // 扫描接口已列出 4.8，正式分支仍为 4.7，旧版误存的更新不能阻止启动。
        QSettings old(paths::appDataDir() + "/maintenance.ini", QSettings::IniFormat);
        old.setValue(key + "/update", true);
        old.sync();
        if (state.action(key, true, false) != GameAction::Ready) return 84;
        const QByteArray response = R"({"retcode":0,"data":{"game_branches":[
            {"game":{"id":"other"},"main":{"tag":"9.0.0"}},
            {"game":{"id":"hsr"},"main":{"tag":"4.7.0"},"pre_download":{"tag":"4.8.0"}}]}})";
        auto release = update;
        release.local = "4.7.0";
        release.latest = gameBranches(response, "hsr")["main"].toObject()["tag"].toString();
        if (release.latest != release.local || !gameBranches(response, "missing").isEmpty()) return 85;
        state.checkedVersion(key, release);
        if (state.action(key, true, false) != GameAction::Ready) return 86;
        release.latest = "4.8.0";
        state.checkedVersion(key, release);
        if (state.action(key, true, false) != GameAction::Update) return 87;
        release.local = "4.8.0";
        state.checkedVersion(key, release);
        if (state.action(key, true, false) != GameAction::Ready) return 88;
        release.latest = "4.7.0";
        if (release.updateAvailable()) return 89;
        state.checkedVersion(key, update);
        state.checkedVersion(key, {});
        if (state.action(key, true, false) != GameAction::Update ||
            state.action(other, true, false) != GameAction::Ready) return 3;
        VerifyReport report;
        report.status = VerifyReport::Status::Problems;
        state.verified(key, report, true);
        report.status = VerifyReport::Status::Canceled;
        state.verified(key, report, true);
        report.status = VerifyReport::Status::Passed;
        state.verified(key, report, false);
        if (state.action(key, true, false) != GameAction::Repair) return 4;
        state.verified(key, report, true);
        if (state.action(key, true, false) != GameAction::Update) return 5;
        state.installed(key);
        if (state.action(key, true, false) != GameAction::Ready ||
            state.action(key, true, true) != GameAction::Repair) return 6;
        state.checkedVersion(key, update);
    }

    Settings settings = makeDefaultSettings();
    settings.gameProxy = {ProxyMode::Custom, "http://127.0.0.1:1"};
    if (!settings.save()) return 7;
    MainWindow window;
    window.show();
    window.findChild<LibraryPage*>()->gameActivated("genshin");
    auto* game = window.findChild<GamePage*>();
    auto* action = game->findChild<QPushButton*>("primary");
    if (!action) return 8;
    auto matches = [&](const QString& text) {
        return action->isVisible() && action->isEnabled() && action->text() == text;
    };
    if (!matches("下载")) return 9;
    game->setInstallDir("");
    if (action->isEnabled()) return 10;
    const auto exe = dir + "/YuanShen.exe";
    if (!write(exe, "")) return 25;
    game->setInstallDir(dir);
    if (!matches("修复")) return 26;
    game->setInstallDir("");
    if (!write(exe, "broken")) return 11;
    game->setInstallDir(dir);
    if (!matches("更新")) return 12;
    game->setLaunchState(GameProcess::State::Running, {});
    if (!matches("停止")) return 13;
    game->setLaunchState(GameProcess::State::Idle, {});
    if (!matches("更新")) return 14;
    action->click();
    if (action->isEnabled() || action->text() != "更新中…") return 76;
    window.findChild<LibraryPage*>()->gameActivated("hsr");
    if (action->text() == "更新中…") return 77;
    window.findChild<LibraryPage*>()->gameActivated("genshin");
    if (action->text() != "更新中…") return 78;
    // 本地拒绝连接后应恢复可重试的更新按钮。
    QElapsedTimer wait;
    wait.start();
    while (!action->isEnabled() && wait.elapsed() < 4000) {
        app.processEvents();
        QThread::msleep(5);
    }
    if (!matches("更新")) return 79;
    game->setRegion(Region::Global);
    game->setInstallDir(dir);
    if (action->isEnabled()) return 15;
    game->setRegion(Region::China);

    const auto manifest = dir + "/pkg_version";
    if (!write(manifest, R"({"remoteName":"YuanShen.exe","fileSize":6,"md5":"5e8ff9bf55ba3508199d22e984129be6"})")) return 16;
    auto* menu = game->findChild<QPushButton*>("verifyFiles")->menu();
    if (!menu || menu->actions().size() != 2 || menu->defaultAction() != menu->actions().first() ||
        menu->actions().first()->text() != "校验游戏文件(推荐)" ||
        menu->actions().last()->text() != "离线校验") return 27;
    auto verify = [&](GamePage* target, QPushButton* primary) {
        target->findChild<QPushButton*>("verifyFiles")->menu()->actions().last()->trigger();
        QElapsedTimer timeout;
        timeout.start();
        while (!primary->isEnabled() && timeout.elapsed() < 3000) {
            app.processEvents();
            QThread::msleep(2);
        }
        app.processEvents();
    };
    verify(game, action);
    auto* warning = window.findChild<QMessageBox*>();
    if (!warning || !warning->isVisible() || !matches("修复")) return 17;
    warning->accept();
    game->setInstallDir(temp.filePath("other"));
    if (!matches("下载")) return 18;
    game->setInstallDir(dir);
    if (!matches("修复")) return 19;
    if (!write(manifest, "invalid")) return 20;
    verify(game, action);
    if (!matches("修复")) return 21;
    window.close();

    update.local = update.latest;
    InstallationState state;
    state.checkedVersion(key, update);
    if (state.action(key, true, false) != GameAction::Repair ||
        state.action(key, false, false) != GameAction::Download) return 22;
    state.installed(key);
    MainWindow restored;
    restored.show();
    restored.findChild<LibraryPage*>()->gameActivated("genshin");
    auto* ready = restored.findChild<GamePage*>();
    ready->setInstallDir(dir);
    auto* start = ready->findChild<QPushButton*>("primary");
    if (!start->isEnabled() || start->text() != "开始游戏") return 23;
    ready->findChild<QPushButton*>("gameSettings")->click();
    auto* fallback = ready->findChild<QPushButton*>("fallbackRepair");
    if (!fallback || fallback->isVisible()) return 28;
    verify(ready, start);
    if (!fallback->isVisible() || !fallback->isEnabled() || start->text() != "开始游戏") return 29;
    ready->setInstallDir(temp.filePath("other"));
    if (fallback->isVisible()) return 30;
    ready->findChild<QPushButton*>("closeGameSettings")->click();
    // 独立页面验证同一按钮的信号分发，不连接实际下载和启动服务。
    GamePage page;
    auto* grab = page.findChild<QCheckBox*>("lockCursor");
    const auto savedPath = qgetenv("PATH");
    qputenv("PATH", temp.path().toUtf8());
    auto prefs = makeDefaultSettings();
    const auto& descriptor = *findGame("genshin");
    page.setGame(descriptor, prefs);
    if (!grab || !grab->isVisibleTo(&page) || grab->text() != "鼠标锁定"
        || !grab->toolTip().contains("未安装 Gamescope")) return 49;
    page.expandAdvanced();
    if (!grab->isVisibleTo(&page) || grab->isEnabled() || grab->isChecked() || !page.gamescope()) return 50;
    if (!QFile::link("/bin/true", temp.filePath("gamescope"))) return 52;
    page.setGame(descriptor, prefs);
    if (!grab->isEnabled() || !grab->isChecked()) return 53;
    grab->click();
    if (page.gamescope()) return 54;
    prefs.game("genshin").gamescope = false;
    page.setGame(descriptor, prefs);
    if (grab->isChecked()) return 55;
    qputenv("PATH", savedPath);
    QList<bool> modes;
    QObject::connect(&page, &GamePage::verifyRequested, [&](bool official) { modes.append(official); });
    for (auto* item : page.findChild<QPushButton*>("verifyFiles")->menu()->actions()) item->trigger();
    if (modes != QList<bool>{true, false}) return 31;
    auto* button = page.findChild<QPushButton*>("primary");
    int downloads = 0, launches = 0, stops = 0;
    QObject::connect(&page, &GamePage::downloadRequested, [&] { ++downloads; });
    QObject::connect(&page, &GamePage::launchRequested, [&] { ++launches; });
    QObject::connect(&page, &GamePage::stopRequested, [&] { ++stops; });
    for (auto mode : {GameAction::Download, GameAction::Update, GameAction::Repair, GameAction::Ready}) {
        page.setGameAction(mode, mode != GameAction::Download);
        button->click();
        page.setBusy(true);
        button->click();
        page.setBusy(false);
    }
    page.setLaunchState(GameProcess::State::Running, {});
    page.setGameAction(GameAction::Update, true);
    button->click();
    if (downloads != 3 || launches != 1 || stops != 1) return 24;
    page.setLaunchState(GameProcess::State::Idle, {});
    page.setGameAction(GameAction::Ready, true);
    auto* preload = page.findChild<QPushButton*>("predownload");
    if (!preload || !preload->isHidden()) return 32;
    page.setPreload("2.0", false, false);
    if (preload->isHidden() || !preload->isEnabled() || preload->text() != "预下载") return 33;
    auto* manage = page.findChild<QPushButton*>("gameSettings");
    if (!manage || preload->parentWidget() != manage->parentWidget()) return 90;
    manage->click();
    if (preload->isVisibleTo(&page)) return 91;
    page.showConfiguration(false);
    if (!preload->isVisibleTo(&page)) return 92;
    page.setPreload("2.0", false, true);
    if (preload->text() != "继续预下载" || !preload->isEnabled()) return 93;
    page.setPreloading(true);
    page.setBusy(true);
    button->click();
    if (launches != 2 || preload->isHidden() || preload->isEnabled() || preload->text() != "预下载中…") return 34;
    page.setBusy(false);
    page.setPreloading(false);
    page.setPreload("2.0", true, true);
    if (preload->isEnabled() || preload->isHidden() || preload->text() != "已完成" || !button->isEnabled()) return 35;
    page.setGameAction(GameAction::Update, true);
    if (!preload->isHidden() || button->text() != "更新") return 36;
    // 使用临时进程验证顶栏日志，不启动真实游戏。
    auto* panel = restored.findChild<TaskPanel*>();
    auto* logs = restored.findChild<LogPanel*>();
    auto* toggle = restored.findChild<QPushButton*>("openLogs");
    if (!logs || !toggle || logs->isVisible()) return 56;
    auto* taskLog = logs->findChild<QPlainTextEdit*>("taskLog");
    auto* launchLog = logs->findChild<QPlainTextEdit*>("launchLog");
    auto panelButton = [&](const QString& text) -> QPushButton* {
        for (auto* b : logs->findChildren<QPushButton*>())
            if (b->text() == text) return b;
        return nullptr;
    };
    auto* tasks = panelButton("任务日志");
    auto* launch = panelButton("启动日志");
    auto* collapse = panelButton("收起");
    if (!tasks || !launch || !collapse || !taskLog || !launchLog || collapse->isVisible()) return 37;
    if (!QDir().mkpath(paths::logDir()) ||
        !write(paths::logDir() + "/genshin_global_test.log", "global-history\n")) return 38;
    toggle->click();
    if (!taskLog->isVisible() || !toggle->isChecked()) return 57;
    launch->click();
    if (!launchLog->isVisible() || !launchLog->toPlainText().isEmpty() || app.activeModalWidget()) return 39;
    ready->setRegion(Region::Global);
    if (launchLog->toPlainText() != "global-history") return 40;
    ready->setRegion(Region::China);
    if (!launchLog->toPlainText().isEmpty()) return 41;
    panel->begin("预下载");
    panel->appendLog("测试补丁 https://user:secret@example.net/file?token=private");
    LogPanel reloaded(nullptr);
    const auto history = reloaded.findChild<QPlainTextEdit*>("taskLog")->toPlainText();
    if (!history.contains("测试补丁") || history.contains("secret") || history.contains("private")) return 51;
    panel->showTransfer(true);
    panel->setProgress(37);
    auto* taskToggle = restored.findChild<QPushButton*>("openTasks");
    if (!taskToggle || !taskToggle->text().contains("37%") || panel->isVisible()) return 64;
    toggle->click();
    app.processEvents();
    const QRect gameArea(ready->mapTo(&restored, QPoint()), ready->size());
    const auto primaryPosition = start->mapTo(&restored, QPoint());
    taskToggle->click();
    app.processEvents();
    if (gameArea != QRect(ready->mapTo(&restored, QPoint()), ready->size()) ||
        primaryPosition != start->mapTo(&restored, QPoint()) ||
        !gameArea.contains(QRect(panel->mapTo(&restored, QPoint()), panel->size()))) return 69;
    auto* speedLimit = panel->findChild<QDoubleSpinBox*>("downloadLimit");
    auto* limitToggle = panel->findChild<QCheckBox*>("downloadLimitEnabled");
    if (!panel->isVisible() || toggle->isChecked() || !speedLimit || !speedLimit->isVisible() ||
        !limitToggle || limitToggle->isChecked() || speedLimit->isEnabled() || panel->rateLimit() ||
        !speedLimit->suffix().isEmpty()) return 65;
    qint64 applied = -1;
    QObject::connect(panel, &TaskPanel::limitChanged, panel, [&](qint64 rate) { applied = rate; });
    limitToggle->click();
    if (!speedLimit->isEnabled() || applied != 10 * 1024 * 1024) return 80;
    speedLimit->setValue(0.5);
    if (applied != 524288) return 81;
    limitToggle->click();
    if (speedLimit->isEnabled() || applied != 0) return 82;
    limitToggle->click();
    if (applied != 524288) return 83;
    panel->setStatus(QString(50000, 'x') + "\nfailed", true);
    app.processEvents();
    if (!gameArea.contains(QRect(panel->mapTo(&restored, QPoint()), panel->size())) ||
        panel->height() > gameArea.height() / 2) return 75;
    panel->setStatus("3.7 GiB / 10 GiB");
    toggle->click();
    if (panel->isVisible() || taskToggle->isChecked()) return 66;
    tasks->click();
    if (!taskLog->isVisible() || launchLog->isVisible()) return 42;
    auto* process = restored.findChild<GameProcess*>();
    LaunchPlan plan;
    plan.program = "/bin/sh";
    plan.args = {"-c", "echo launch-test-output"};
    plan.workingDirectory = dir;
    plan.gameExecutable = exe;
    QString error;
    if (!process->start(plan, paths::logDir() + "/genshin_china_test.log", &error)) return 43;
    if (launchLog->isVisible() || !tasks->isChecked() || !taskLog->isVisible() ||
        panel->isVisible()) return 44;
    launch->click();
    if (!launchLog->isVisible() || !launchLog->toPlainText().contains("启动时间")) return 58;
    collapse->click();
    if (launchLog->isVisible() || collapse->isVisible() || taskLog->isVisible()) return 45;
    if (!process->waitForFinished(3000) || launchLog->isVisible()) return 46;
    if (toggle->isChecked()) return 59;
    toggle->click();
    if (!launchLog->toPlainText().contains("\nlaunch-test-output\n") ||
        taskLog->toPlainText().contains("launch-test-output") || !launchLog->isVisible()) return 47;
    tasks->click();
    if (!taskLog->toPlainText().contains("预下载") || !taskLog->isVisible() || launchLog->isVisible()) return 48;
    toggle->click();
    if (!process->start(plan, paths::logDir() + "/genshin_china_second.log", &error)) return 60;
    if (logs->isVisible() || toggle->isChecked() || !process->waitForFinished(3000)) return 61;
    if (logs->isVisible()) return 62;
    toggle->click();
    launch->click();
    if (!launchLog->toPlainText().contains("launch-test-output")) return 63;
    panel->finish();
    panel->setStatus("发生错误", true);
    if (!taskToggle->text().contains("!") || !taskToggle->toolTip().contains("发生错误")) return 67;
    panel->setStatus("完成");
    if (taskToggle->text() != "任务") return 68;
    app.processEvents();
    const QRect logBox = logs->geometry();
    if (gameArea != QRect(ready->mapTo(&restored, QPoint()), ready->size()) ||
        primaryPosition != start->mapTo(&restored, QPoint()) ||
        !gameArea.contains(QRect(logs->mapTo(&restored, QPoint()), logs->size())) ||
        logBox.height() > 320) return 70;
    for (int i = 0; i < 5100; ++i) logs->appendLaunchLog(QString("launch row %1").arg(i));
    app.processEvents();
    auto* scroll = launchLog->verticalScrollBar();
    if (launchLog->blockCount() != 5000 || scroll->maximum() <= 0 ||
        launchLog->document()->firstBlock().text() != "launch row 100" ||
        launchLog->document()->lastBlock().text() != "launch row 5099") return 71;
    scroll->setValue(100);
    logs->appendLaunchLog("new entry");
    if (scroll->value() == scroll->maximum()) return 72;
    tasks->click();
    for (int i = 0; i < 2100; ++i) logs->appendLog(QString("task row %1").arg(i));
    logs->appendLog("START" + QString(50000, 'a') + "END");
    app.processEvents();
    const auto last = taskLog->document()->lastBlock().text();
    if (taskLog->blockCount() != 2000 || last.size() > 4100 ||
        !last.startsWith("START") || !last.endsWith("END") ||
        taskLog->horizontalScrollBar()->maximum() <= 0 || logs->geometry() != logBox ||
        primaryPosition != start->mapTo(&restored, QPoint())) return 73;
    restored.resize(640, 600);
    app.processEvents();
    if (logs->height() > ready->height() / 2 || logs->width() > ready->width()) return 74;
    restored.close();
    return 0;
}
