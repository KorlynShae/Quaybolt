#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTemporaryDir>

#include "GamePage.h"
#include "LibraryPage.h"
#include "MainWindow.h"
#include "SettingsPage.h"
#include "Translations.h"

using namespace quaybolt;

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid() || argc != 2) return 1;
    qputenv("QUAYBOLT_DATA_HOME", dir.path().toUtf8());
    if (resolveLanguage("system", {"fr-FR", "zh-Hant-TW", "en"}) != "zh" ||
        resolveLanguage("system", {"ja-JP", "ko"}) != "ja" ||
        resolveLanguage("system", {"de-DE"}) != "en" ||
        resolveLanguage("ko", {"en-US"}) != "ko") return 2;

    const QString lang = argv[1];
    const QMap<QString, QString> voices{{"zh","zh-cn"}, {"en","en-us"}, {"ja","ja-jp"}, {"ko","ko-kr"}};
    const QMap<QString, QString> titles{{"zh","设置"}, {"en","Settings"}, {"ja","設定"}, {"ko","설정"}};
    if (Settings::startupLanguage() != lang || voiceForLanguage(lang) != voices.value(lang)) return 3;
    Translations translations(lang);
    MainWindow window;
    if (window.findChild<QPushButton*>("openSettings")->text() != titles.value(lang)) return 4;
    auto* library = window.findChild<LibraryPage*>();
    auto* page = window.findChild<GamePage*>();
    window.resize(640, 720);
    window.show();
    app.processEvents();
    const auto cards = library->findChildren<QPushButton*>("gameCard");
    if (cards.size() != games().size()) return 12;
    for (auto* card : cards) {
        const auto badges = card->findChildren<QLabel*>("coverState");
        if (badges.size() != 2 || badges.first()->geometry().intersects(badges.last()->geometry())) return 13;
        for (auto* badge : badges) {
            const auto textSize = badge->fontMetrics().size(Qt::TextSingleLine, badge->text());
            if (badge->wordWrap() || !badge->parentWidget()->rect().contains(badge->geometry()) ||
                textSize.width() > badge->contentsRect().width() ||
                textSize.height() > badge->contentsRect().height()) return 14;
        }
        auto* title = card->findChild<QLabel*>("libraryTitle");
        if (!title || title->heightForWidth(title->width()) > title->height() ||
            !card->rect().contains(title->geometry())) return 15;
    }
    for (const auto& game : games()) {
        library->gameActivated(game.id);
        for (Region region : {Region::China, Region::Global}) {
            page->setRegion(region);
            const auto id = voices.value(lang);
            const auto root = page->installDir();
            if (page->gameAction() != GameAction::Download ||
                initialVoiceForInstall(game, region, root, id) != id) return 5;
            const auto hint = Text::tr("首次安装将下载%1语音包").arg(voiceName(id));
            bool found = false;
            for (auto* label : page->findChildren<QLabel*>()) found |= label->text() == hint;
            if (!found || (lang != "zh" && hint.contains("首次安装"))) return 6;
            if (!QDir().mkpath(root)) return 7;
            for (const auto& marker : QStringList{game.executableFor(region), "pkg_version", ".version"}) {
                QFile file(root + "/" + marker);
                if (!file.open(QIODevice::WriteOnly)) return 8;
                file.close();
                if (!initialVoiceForInstall(game, region, root, id).isEmpty() || !file.remove()) return 9;
            }
        }
    }
    auto* selector = window.findChild<QComboBox*>("uiLanguage");
    if (!selector || selector->count() != 5 || selector->currentData() != "system") return 10;
    for (const QString& value : QStringList{"en", "ja", "ko", "zh", "system"}) {
        selector->setCurrentIndex(selector->findData(value));
        selector->activated(selector->currentIndex());
        if (Settings::load().uiLanguage != value ||
            Settings::startupLanguage() != (value == "system" ? lang : value)) return 11;
    }
    return 0;
}
