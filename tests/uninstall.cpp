#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>

#include "GameDirectoryLock.h"
#include "GamePage.h"
#include "GamePatch.h"
#include "Library.h"
#include "LibraryPage.h"
#include "MainWindow.h"

using namespace quaybolt;

static bool sample(const QString& path) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(file).path()) && file.open(QIODevice::WriteOnly) && file.write("test") == 4;
}

int main(int argc, char** argv) {
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    qputenv("QUAYBOLT_DATA_HOME", temp.path().toUtf8());
    qputenv("XDG_DATA_HOME", temp.path().toUtf8());
    QApplication app(argc, argv);
    auto settings = makeDefaultSettings();
    const auto& game = *findGame("genshin");
    auto& config = settings.game(game.id).regions["china"];
    config.language = "ja-jp";
    const auto root = config.installDir;
    const auto other = settings.regionConfig(game, Region::Global).installDir + "/GenshinImpact.exe";
    const QStringList files{"YuanShen.exe", "pkg_version", "Audio_Japanese_pkg_version",
        "YuanShen_Data/StreamingAssets/AudioAssets/Japanese/a.pck",
        "YuanShen_Data/Persistent/AudioAssets/Chinese/b.hash", "ScreenShot/photo.png"};
    for (const auto& file : files)
        if (!sample(root + "/" + file)) return 2;
    if (!sample(other) || !settings.save()) return 3;
    const auto cache = patchCache(game.id, Region::China, root);
    const auto index = updateStatePath(root);
    const auto prefix = index + "/" + officialGameId(game.id, Region::China) + "-";
    if (!sample(cache + "/complete") || !sample(index + "/keep")) return 4;
    for (const auto& category : game.voices + QStringList{"game"})
        if (!sample(prefix + category + ".json")) return 5;

    auto shared = settings;
    shared.game(game.id).regions["global"].installDir = root;
    if (isDedicatedGameDirectory(shared, game, Region::China, root) ||
        !QFile::link(root, temp.filePath("alias")) ||
        isDedicatedGameDirectory(settings, game, Region::China, temp.filePath("alias"))) return 6;
    MainWindow window;
    window.show();
    window.findChild<LibraryPage*>()->gameActivated(game.id);
    auto* page = window.findChild<GamePage*>();
    page->findChild<QPushButton*>("gameSettings")->click();
    auto* button = page->findChild<QPushButton*>("uninstallGame");
    if (!button || !button->isVisible() || !button->isEnabled()) return 7;
    page->setBusy(true);
    if (button->isEnabled()) return 8;
    page->setBusy(false);
    page->setLaunchState(GameProcess::State::Running, {});
    if (button->isEnabled()) return 9;
    page->setLaunchState(GameProcess::State::Idle, {});
    for (bool confirm : {false, true}) {
        bool valid = false;
        QTimer::singleShot(0, &window, [&] {
            auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget());
            if (!box) return;
            GameDirectoryLock lock;
            valid = box->text().contains(root) && box->text().contains("中文") &&
                    box->text().contains("日语") && box->defaultButton() == box->button(QMessageBox::Cancel) &&
                    !lock.acquire(root, GameDirectoryLock::Mode::Exclusive, nullptr);
            if (valid && confirm) {
                for (auto* item : box->buttons())
                    if (box->buttonRole(item) == QMessageBox::DestructiveRole) return item->click();
            }
            box->reject();
        });
        button->click();
        if (!valid) return 10;
        if (!confirm && (!QFileInfo::exists(root + "/YuanShen.exe") || !QFileInfo::exists(cache + "/complete")
                        || page->language() != "ja-jp")) return 11;
    }
    if (QFileInfo::exists(root) || !QFileInfo::exists(other) || QFileInfo::exists(cache) ||
        !QFileInfo::exists(index + "/keep") || button->isVisible() ||
        page->gameAction() != GameAction::Download || !page->language().isEmpty() ||
        !Settings::load().regionConfig(game, Region::China).language.isEmpty()) return 12;
    for (const auto& category : game.voices + QStringList{"game"})
        if (QFileInfo::exists(prefix + category + ".json")) return 13;
    const auto trashed = temp.filePath("Trash/files/china");
    for (const auto& file : files)
        if (!QFileInfo::exists(trashed + "/" + file)) return 14;
    if (!QDir().rename(trashed, root) || detectVoicePacks(game, Region::China, root).size() != 2) return 15;
    return 0;
}
