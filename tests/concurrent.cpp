#include "GamePage.h"
#include "LibraryPage.h"
#include "MainWindow.h"
#include "TaskPanel.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdio>

using namespace quaybolt;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "failed at line %d: %s\n", __LINE__, #test); return 1; } } while (false)

static bool waitUntil(const std::function<bool()>& done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 5000) {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    return done();
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir root;
    CHECK(root.isValid() && argc == 2);
    qputenv("QUAYBOLT_DATA_HOME", root.path().toUtf8());
    qputenv("XDG_CACHE_HOME", root.filePath("cache").toUtf8());
    auto settings = makeDefaultSettings();
    settings.gameProxy = {ProxyMode::Custom, "http://127.0.0.1:1"};
    settings.umu.path = root.filePath("umu-run");
    settings.proton.path = root.filePath("proton");
    QFile runner(settings.umu.path);
    CHECK(runner.open(QIODevice::WriteOnly));
    runner.write("#!/bin/sh\necho running-${1##*/}\nexec \"$1\" 30\n");
    runner.close();
    CHECK(runner.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    CHECK(QDir().mkpath(settings.proton.path));
    CHECK(QFile::copy(argv[1], settings.proton.path + "/proton"));
    for (const auto& game : games()) {
        auto& config = settings.game(game.id);
        config.gamescope = false;
        const auto dir = config.regions["china"].installDir;
        CHECK(QDir().mkpath(dir));
        CHECK(QFile::copy(argv[1], dir + "/" + game.chinaExe));
    }
    CHECK(settings.save());
    MainWindow window;
    window.show();
    auto* library = window.findChild<LibraryPage*>();
    auto* page = window.findChild<GamePage*>();
    auto* primary = page->findChild<QPushButton*>("primary");
    auto* genshin = window.findChild<GameProcess*>("genshin_china");
    auto* hsr = window.findChild<GameProcess*>("hsr_china");
    auto* panel = window.findChild<TaskPanel*>();
    auto* status = panel->findChild<QLabel*>("taskStatus");
    CHECK(genshin && hsr && status);
    auto open = [&](const QString& id) { library->gameActivated(id); };

    // 校验结果即使已经排队，切换到另一游戏也应立即允许启动。
    open("hsr");
    page->verifyRequested(false);
    CHECK(!primary->isEnabled());
    open("genshin");
    CHECK(primary->isEnabled() && primary->text() == "开始游戏");
    primary->click();
    CHECK(genshin->isActive());
    CHECK(waitUntil([&] { return genshin->state() == GameProcess::State::Running; }));

    const auto firstLog = genshin->logPath();
    open("hsr");
    const auto originalDir = page->installDir();
    const auto alias = root.filePath("running-alias");
    CHECK(QFile::link(settings.game("genshin").regions["china"].installDir, alias));
    page->setInstallDir(alias + "/not-created/new");
    CHECK(!primary->isEnabled() && !QFileInfo::exists(alias + "/not-created"));
    page->setInstallDir(originalDir);

    // 使用不可用的本地代理，让更新停在清单重试阶段，无需访问游戏服务器。
    InstallationState state;
    VersionInfo version;
    version.ok = true;
    version.local = "1.0";
    version.latest = "2.0";
    const auto target = InstallationState::key("hsr", Region::China, settings.game("hsr").regions["china"].installDir);
    state.checkedVersion(target, version);
    open("hsr");
    CHECK(primary->isEnabled() && primary->text() == "更新");
    primary->click();
    CHECK(!primary->isEnabled() && primary->text() == "更新中…");
    open("genshin");
    CHECK(primary->isEnabled() && primary->text() == "停止");
    primary->click();
    CHECK(waitUntil([&] { return !genshin->isActive(); }));
    CHECK(primary->isEnabled() && primary->text() == "开始游戏");
    primary->click();
    CHECK(genshin->isActive());
    open("hsr");
    CHECK(!primary->isEnabled() && primary->text() == "更新中…");
    panel->cancelRequested();
    CHECK(waitUntil([&] { return primary->isEnabled(); }));
    CHECK(genshin->isActive() && primary->text() == "更新");

    state.installed(target);
    open("hsr");
    CHECK(primary->text() == "开始游戏");
    const auto taskStatus = status->text();
    primary->click();
    CHECK(waitUntil([&] { return hsr->state() == GameProcess::State::Running &&
                                 genshin->state() == GameProcess::State::Running; }));
    CHECK(firstLog != genshin->logPath());
    CHECK(hsr->logPath() != genshin->logPath() && status->text() == taskStatus);
    window.findChild<QPushButton*>("openLogs")->click();
    auto* logs = window.findChild<LogPanel*>();
    for (auto* button : logs->findChildren<QPushButton*>())
        if (button->text() == "启动日志") button->click();
    auto* view = logs->findChild<QPlainTextEdit*>("launchLog");
    CHECK(view->toPlainText().contains("running-StarRail.exe") && !view->toPlainText().contains("running-YuanShen.exe"));
    open("genshin");
    CHECK(view->toPlainText().contains("running-YuanShen.exe") && !view->toPlainText().contains("running-StarRail.exe"));
    CHECK(!logs->findChild<QPlainTextEdit*>("taskLog")->toPlainText().contains("running-"));
    primary->click();
    open("hsr");
    CHECK(waitUntil([&] { return !genshin->isActive(); }));
    CHECK(hsr->isActive() && primary->text() == "停止" && status->text() == taskStatus);
    open("genshin");
    primary->click();
    CHECK(genshin->isActive());
    QTimer::singleShot(0, &window, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget())) box->button(QMessageBox::Yes)->click();
    });
    window.close();
    CHECK(waitUntil([&] { return !window.isVisible() && !hsr->isActive() && !genshin->isActive(); }));
    return 0;
}
