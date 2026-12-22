#include "GamePage.h"
#include "LibraryPage.h"
#include "MainWindow.h"
#include "Paths.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>

using namespace quaybolt;

static bool sample(const QString& path, const QByteArray& content = "sample") {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly) &&
           file.write(content) == content.size() && file.setPermissions(QFile::ReadOwner | QFile::ExeOwner);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir root;
    if (!root.isValid()) return 1;
    qputenv("QUAYBOLT_DATA_HOME", root.path().toUtf8());
    qputenv("XDG_CACHE_HOME", root.filePath("cache").toUtf8());
    const auto old = root.filePath("old");
    auto settings = makeDefaultSettings();
    settings.umu.path = root.filePath("umu-run");
    settings.proton.path = root.filePath("proton");
    auto& game = settings.game("genshin");
    game.gamescope = false;
    game.regions["china"].winePrefix = old;
    settings.gameProxy = {ProxyMode::Custom, "http://127.0.0.1:1"};
    if (!sample(old + "/user.reg") || !sample(old + "/system.reg") ||
        !sample(old + "/drive_c/sample") || !sample(game.regions["china"].installDir + "/YuanShen.exe") ||
        !sample(settings.proton.path + "/proton") ||
        !sample(settings.umu.path, "#!/bin/sh\nprintf '%s' \"$WINEPREFIX\" > \"$QUAYBOLT_DATA_HOME/actual\"\n") ||
        !settings.save()) return 2;
    MainWindow window;
    window.show();
    window.findChild<LibraryPage*>()->gameActivated("genshin");
    auto* page = window.findChild<GamePage*>();
    page->setRegion(Region::Global);
    page->setRegion(Region::China);
    page->findChild<QPushButton*>("primary")->click();
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000) {
        app.processEvents();
        if (QFileInfo::exists(root.filePath("actual")) && !window.findChild<GameProcess*>()->isActive()) break;
        QThread::msleep(10);
    }
    const auto target = paths::defaultPrefix("genshin", Region::China);
    QFile actual(root.filePath("actual"));
    if (!actual.open(QIODevice::ReadOnly) || actual.readAll() != target.toUtf8()) return 3;
    if (!QFileInfo::exists(target + "/drive_c/sample") || !QFileInfo::exists(old + "/drive_c/sample")) return 4;
    window.close();
    const auto saved = Settings::load().game("genshin").regions["china"];
    if (!saved.legacyPrefix.isEmpty() || saved.winePrefix != target) return 5;
    return 0;
}
