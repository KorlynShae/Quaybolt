#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include "GamePage.h"
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QThread>

#ifdef QUAYBOLT_PORTAL
#include <QDBusConnection>
#include <QDBusVariant>
#endif

#include "LibraryPage.h"
#include "MainWindow.h"
#include "Scenery.h"
#include "Settings.h"
#include "SettingsPage.h"
#include <QComboBox>

using namespace quaybolt;

#ifdef QUAYBOLT_PORTAL
class Portal : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.Settings")
public slots:
    QDBusVariant Read(const QString&, const QString&) {
        return QDBusVariant(QVariant::fromValue(QDBusVariant(1u)));
    }
signals:
    void SettingChanged(const QString& group, const QString& key, const QDBusVariant& value);
};
#endif

static bool waitForTheme(bool dark) {
    QElapsedTimer timer;
    timer.start();
    do {
        qApp->processEvents();
        if ((qApp->palette().window().color().lightness() < 128) == dark) return true;
        QThread::msleep(10);
    } while (timer.elapsed() < 1500);
    return false;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir data;
    if (!data.isValid()) return 1;
    qputenv("QUAYBOLT_DATA_HOME", data.path().toUtf8());
#ifdef QUAYBOLT_PORTAL
    const bool mock = app.arguments().contains("--isolated-bus");
    Portal portal;
    if (mock) {
        // Use a separate client connection so older Qt versions deliver portal signals.
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "mock-portal");
        if (!bus.registerService("org.freedesktop.portal.Desktop") ||
            !bus.registerObject("/org/freedesktop/portal/desktop", &portal,
                QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) return 2;
    }
#endif
    {
        LibraryPage library;
        library.resize(800, 620);
        auto config = makeDefaultSettings();
        auto& first = config.game(games().first().id);
        first.region = Region::Global;
        first.regions["global"].installDir = data.path();
        QFile exe(data.filePath(games().first().executableFor(Region::Global)));
        if (!exe.open(QIODevice::WriteOnly) || exe.write("sample") != 6) return 30;
        exe.close();
        library.refresh(config);
        library.show();
        app.processEvents();
        const auto cards = library.findChildren<QPushButton*>("gameCard");
        if (cards.size() < 2 || cards[0]->y() != cards[1]->y()) return 24;
        auto* card = cards.first();
        auto* title = card->findChild<QLabel*>("libraryTitle");
        auto* badge = card->findChild<QLabel*>("coverState");
        auto* picker = card->findChild<QPushButton*>("coverPicker");
        const auto badges = card->findChildren<QLabel*>("coverState");
        if (badges.size() != 2 || !badges[0]->text().contains("国服 · 未安装") ||
            !badges[1]->text().contains("国际服 · 已安装") || !badges[1]->property("selected").toBool() ||
            badges[0]->property("selected").toBool()) return 31;
        if (!title || !badge || picker || card->height() <= card->width() ||
            !card->rect().contains(title->geometry())) return 25;
        auto hit = [&](QWidget* part) {
            return library.childAt(part->mapTo(&library, part->rect().center()));
        };
        if (hit(title) != card || hit(badge) != card || hit(badge->parentWidget()) != card ||
            hit(badges[1]) != card) return 26;
        QString selected;
        QObject::connect(&library, &LibraryPage::gameActivated, [&](const QString& id) { selected = id; });
        card->click();
        if (selected != games().first().id) return 28;
        library.resize(345, 620);
        app.processEvents();
        if (cards[1]->y() <= card->geometry().bottom()) return 29;
    }
    {
        MainWindow w;
        w.show();
        auto* system = w.findChild<QPushButton*>("theme-system");
        auto* light = w.findChild<QPushButton*>("theme-light");
        auto* dark = w.findChild<QPushButton*>("theme-dark");
        if (!light || !dark || !system || !system->isChecked()) return 4;
        auto* open = w.findChild<QPushButton*>("openSettings");
        auto* settings = w.findChild<SettingsPage*>();
        if (!open || !settings || system->isVisible() || open->mapTo(&w, QPoint()).x() < w.width() / 2) return 18;
        open->click();
        auto* cache = settings->findChild<QSpinBox*>("shaderCacheGiB");
        if (!cache || !cache->isVisible() || cache->value() != 10) return 32;
        const auto newRoot = data.filePath("new-library/games");
        settings->setLibraryRoot(newRoot);
        cache->setValue(16);
        if (!settings->hasUnsavedEdits()) return 33;
        settings->saveRequested();
        if (settings->hasUnsavedEdits() || Settings::load().shaderCacheGiB != 16) return 34;
        auto* colors = settings->findChild<QPushButton*>("settings-appearance");
        auto* components = settings->findChild<QPushButton*>("settings-umu");
        auto* versions = settings->findChild<ComponentPage*>("umuPage");
        if (!colors || !components || !versions || !colors->isVisible()) return 19;
        components->click();
        if (!versions->isVisible() || components->x() != colors->x() || components->y() <= colors->y()) return 20;
        const auto root = Settings::load().libraryRoot;
        if (root != newRoot || Settings::load().game("hsr").regions["global"].installDir !=
            newRoot + "/Honkai_Star_Rail/global") return 43;
        const auto draft = data.filePath("draft");
        settings->setLibraryRoot(draft);
        colors->click();
        if (!system->isVisible() || versions->isVisible()) return 21;
#ifdef QUAYBOLT_PORTAL
        if (mock) {
            if (!waitForTheme(true)) return 5;
            emit portal.SettingChanged("org.freedesktop.appearance", "color-scheme", QDBusVariant(2u));
            if (!waitForTheme(false)) return 6;
            light->click();
            emit portal.SettingChanged("org.freedesktop.appearance", "color-scheme", QDBusVariant(1u));
            for (int i = 0; i < 15; ++i) {
                app.processEvents();
                QThread::msleep(5);
            }
            if (!waitForTheme(false)) return 7;
            system->click();
            if (!waitForTheme(true)) return 8;
        }
#endif
        light->click();
        if (!waitForTheme(false) || Settings::load().theme != "light") return 9;
        dark->click();
        if (!waitForTheme(true) || Settings::load().theme != "dark") return 10;
        Settings edited = Settings::load();
        if (edited.libraryRoot != root) return 22;
        settings->applyTo(edited);
        if (!settings->hasUnsavedEdits() || edited.libraryRoot != draft) return 23;
        settings->markClean();
        settings->setSettings(Settings::load());
        auto* library = w.findChild<LibraryPage*>();
        auto* back = settings->findChild<QPushButton*>("backFromSettings");
        if (!back || !back->isVisible()) return 36;
        back->click();
        if (!library->isVisible()) return 37;
        library->gameActivated("hsr");
        auto* game = w.findChild<GamePage*>();
        game->setRegion(Region::Global);
        if (Settings::load().game("hsr").region != Region::Global) return 11;
        game->findChild<QPushButton*>("gameSettings")->click();
        open->click();
        open->click();
        settings->setEditingEnabled(false);
        if (!back->isEnabled()) return 38;
        back->click();
        settings->setEditingEnabled(true);
        auto* gameBack = game->findChild<QPushButton*>("closeGameSettings");
        if (!gameBack->isVisible() || game->region() != Region::Global) return 39;
        gameBack->click();
        open->click();
        back->click();
        if (!game->findChild<QPushButton*>("primary")->isVisible()) return 40;
        auto* libraryBack = game->findChild<QPushButton*>("backToLibrary");
        if (!libraryBack || !libraryBack->isVisible() || libraryBack->text() != gameBack->text() ||
            libraryBack->mapTo(game, QPoint()).x() > 32 || libraryBack->mapTo(game, QPoint()).y() > 20) return 41;
        libraryBack->click();
        app.processEvents();
        if (!library->isVisible() || libraryBack->isVisible()) return 42;
        bool selected = false;
        for (auto* tile : library->findChildren<QPushButton*>("gameCard")) {
            if (!tile->isVisible() || !tile->accessibleName().contains(findGame("hsr")->displayName)) continue;
            for (auto* label : tile->findChildren<QLabel*>("coverState"))
                if (label->property("region") == "global" && label->property("selected").toBool()) selected = true;
        }
        if (!selected) return 12;
        w.close();
    }
    auto stale = Settings::load();
    const auto installed = stale.libraryRoot + "/Genshin_Impact/china";
    QFile installedExe(installed + "/YuanShen.exe");
    if (!installedExe.open(QIODevice::WriteOnly) || installedExe.write("sample") != 6) return 44;
    installedExe.close();
    stale.game("genshin").regions["china"].installDir = data.filePath("missing");
    if (!stale.save()) return 45;
    MainWindow restored;
    if (restored.findChild<QSpinBox*>("shaderCacheGiB")->value() != 16) return 35;
    if (!restored.findChild<QPushButton*>("theme-dark")->isChecked()) return 15;
    restored.findChild<LibraryPage*>()->gameActivated("hsr");
    if (restored.findChild<GamePage*>()->region() != Region::Global) return 16;
    restored.findChild<LibraryPage*>()->gameActivated("genshin");
    if (restored.findChild<GamePage*>()->region() != Region::China) return 17;
    if (restored.findChild<GamePage*>()->installDir() != installed) return 46;
    restored.findChild<QPushButton*>("theme-system")->click();
    return Settings::load().theme == "system" ? 0 : 17;
}

#include "appearance.moc"
