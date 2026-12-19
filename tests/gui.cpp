// 用本地压缩包走真实的组件下载、安装和退出流程。
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QCryptographicHash>
#include <QFile>
#include <QLabel>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include "MainWindow.h"
#include "GamePage.h"
#include "LibraryPage.h"
#include "Paths.h"
#include <QLineEdit>
#include "SettingsPage.h"

using namespace quaybolt;

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    qputenv("QUAYBOLT_DATA_HOME", dir.path().toUtf8());
    Settings settings = makeDefaultSettings();
    settings.umu.installRoot = dir.filePath("custom");
    if (!settings.save()) return 2;
    const auto config = paths::configFile();
    QFile damaged(config);
    if (!damaged.open(QIODevice::WriteOnly) || damaged.write("{broken") != 7) return 9;
    damaged.close();
    {
        MainWindow recovery;
        recovery.show();
        recovery.close();
    }
    if (!damaged.open(QIODevice::ReadOnly) || damaged.readAll() != "{broken") return 10;
    damaged.close();
    {
        MainWindow recovery;
        recovery.findChild<SettingsPage*>()->saveRequested();
        const auto backups = QFileInfo(config).dir().entryList({"config.json.bak-*"});
        if (backups.size() != 1 || Settings::load().recoveryRequired) return 11;
        QFile backup(QFileInfo(config).dir().filePath(backups.first()));
        if (!backup.open(QIODevice::ReadOnly) || backup.readAll() != "{broken") return 12;
    }
    const QStringList args{"-name", "two words", "", "a\"b", "C:\\two words\\"};
    settings.game("hsr").protonVersion = "missing";
    settings.game("hsr").extraArgs = args;
    if (!settings.save()) return 13;
    {
        MainWindow edit;
        edit.show();
        edit.findChild<LibraryPage*>()->gameActivated("hsr");
        auto* game = edit.findChild<GamePage*>();
        auto* line = game->findChild<QLineEdit*>("launchArguments");
        line->setModified(true);
        if (game->extraArgs() != args || game->protonVersion() != "missing") return 14;
        edit.close();
    }
    const auto saved = Settings::load().game("hsr");
    if (saved.extraArgs != args || saved.protonVersion != "missing") return 15;
    // 本地代理拖住自动版本请求，切换到空目录后再返回，旧结果不能污染新目标。
    {
        QTcpServer proxy;
        if (!proxy.listen(QHostAddress::LocalHost)) return 16;
        qunsetenv("NO_PROXY");
        qunsetenv("no_proxy");
        settings.gameProxy = {ProxyMode::Custom, QString("http://127.0.0.1:%1").arg(proxy.serverPort())};
        QFile exe(dir.filePath("StarRail.exe"));
        if (!exe.open(QIODevice::WriteOnly) || exe.write("sample") != 6 || !settings.save()) return 17;
        exe.close();
        MainWindow check;
        check.show();
        check.findChild<LibraryPage*>()->gameActivated("hsr");
        auto* game = check.findChild<GamePage*>();
        game->setInstallDir(dir.path());
        // 管理语音和切换首选均为本地操作。取消删除不会启动后台任务。
        const auto audio = dir.filePath("StarRail_Data/Persistent/Audio/AudioPackage/Windows/English(US)");
        QDir().mkpath(audio);
        QFile pack(audio + "/External0.pck");
        if (!pack.open(QIODevice::WriteOnly) || pack.write("voice") != 5) return 21;
        pack.close();
        bool selected = false;
        QTimer::singleShot(0, &check, [&] {
            auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
            if (!dialog) return;
            auto* prefer = dialog->findChild<QPushButton*>("prefer-en-us");
            auto* remove = dialog->findChild<QPushButton*>("remove-en-us");
            if (prefer && remove) {
                prefer->click();
                selected = game->language() == "en-us";
                QTimer::singleShot(0, dialog, [&] {
                    if (auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget())) box->reject();
                });
                remove->click();
            }
            dialog->reject();
        });
        auto* log = check.findChild<QPlainTextEdit*>("taskLog");
        if (!log) return 22;
        const auto beforeVoices = log->toPlainText();
        game->manageVoicesRequested();
        if (!selected || !pack.exists() || log->toPlainText() != beforeVoices || check.findChild<QThread*>())
            return 22;
        QFile manifest(dir.filePath("pkg_version"));
        if (!manifest.open(QIODevice::WriteOnly)) return 23;
        manifest.write(R"({"remoteName":"StarRail.exe","fileSize":6,"md5":"5e8ff9bf55ba3508199d22e984129be6"})");
        manifest.close();
        game->verifyRequested(false);
        if (!log->toPlainText().contains("pkg_version")) return 24;
        for (auto* button : check.findChildren<QPushButton*>())
            if (button->text() == "任务日志") button->click();
        if (!log->isVisible()) return 25;
        QEventLoop loop;
        bool requested = false;
        QObject::connect(&proxy, &QTcpServer::newConnection, &loop, [&] {
            requested = true;
            game->setInstallDir(dir.filePath("empty"));
            proxy.nextPendingConnection()->abort();
        });
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (requested && !check.findChild<QThread*>()) loop.quit();
        });
        poll.start(25);
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
        if (!requested || check.findChild<QThread*>()) return 18;
        if (!log->toPlainText().contains("正在校验 1/1") || !log->toPlainText().contains("校验结果")) return 26;
        bool reset = false;
        for (auto* label : game->findChildren<QLabel*>()) reset |= label->text() == "尚未查询";
        if (!reset) return 19;
        check.close();
        settings.gameProxy = {};
        if (!settings.save()) return 20;
    }
    QFile entry(dir.filePath("umu-run"));
    if (!entry.open(QIODevice::WriteOnly) || entry.write("test") != 4) return 3;
    entry.close();
    if (!entry.setPermissions(QFileDevice::ReadOwner | QFileDevice::ExeOwner)) return 8;
    QFile archive(dir.filePath("umu.tar.gz"));
    if (QProcess::execute("tar", {"-czf", archive.fileName(), "-C", dir.path(), "umu-run"}) ||
        !archive.open(QIODevice::ReadOnly)) return 4;
    const QString hash = QCryptographicHash::hash(archive.readAll(), QCryptographicHash::Sha256).toHex();
    MainWindow window;
    window.show();
    auto* page = window.findChild<SettingsPage*>();
    if (!page) return 5;
    const auto install = [&](const QString& version) {
        page->installFromUrlRequested(ComponentKind::Umu, QUrl::fromLocalFile(archive.fileName()).toString(),
                                      hash, version);
    };
    install("1.0");
    QTimer poll;
    const QString path = settings.umu.installRoot + "/1.0/umu-run";
    int phase = 0;
    QObject::connect(&poll, &QTimer::timeout, [&] {
        if (!page->isEnabled()) return;
        const auto current = Settings::load().umu;
        if (phase == 0 && current.path == path) {
            auto* version = page->findChild<QLabel*>("umuCurrent");
            if (!version || version->text() != "1.0" || !current.entries.first().managed) {
                app.exit(27);
                return;
            }
            phase = 1;
            install("1.1");
        } else if (phase == 1) {
            auto* prompt = qobject_cast<QMessageBox*>(app.activeModalWidget());
            if (!prompt) return;
            if (current.path != path || current.entries.size() != 2) { app.exit(28); return; }
            phase = 2;
            prompt->button(QMessageBox::No)->click();
        } else if (phase == 2) {
            if (current.path != path) { app.exit(29); return; }
            poll.stop();
            const auto id = current.entries.last().id;
            page->componentChangeRequested({ComponentKind::Umu, ComponentChange::Select, id, {}});
            if (Settings::load().umu.currentId != id) { app.exit(30); return; }
            install("2.0");
            window.close();
        }
    });
    poll.start(25);
    QTimer::singleShot(10000, &app, [] { QCoreApplication::exit(6); });
    const int result = app.exec();
    if (result) return result;
    return QFileInfo(path).isFile() && !QFileInfo::exists(settings.umu.installRoot + "/2.0") ? 0 : 7;
}
