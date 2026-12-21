#include "Translations.h"
#include <QApplication>
#include <cstdio>
#include <string_view>
#include <QStyleFactory>
#include <QTimer>

#include "MainWindow.h"
#include "Theme.h"
#include "Settings.h"
#include "Verify.h"

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::puts("Quaybolt " QUAYBOLT_VERSION);
        return 0;
    }
    // Keep bundled libraries private to the launcher. UMU and system tools
    // must inherit the desktop session's original library search path.
    if (qEnvironmentVariableIsSet("QUAYBOLT_APPIMAGE_LD")) {
        const auto original = qgetenv("QUAYBOLT_APPIMAGE_LD");
        if (original.isEmpty()) qunsetenv("LD_LIBRARY_PATH");
        else qputenv("LD_LIBRARY_PATH", original);
        qunsetenv("QUAYBOLT_APPIMAGE_LD");
    }
    QApplication app(argc, argv);
    QApplication::setApplicationVersion(QUAYBOLT_VERSION);
    QApplication::setApplicationName("Quaybolt");
    quaybolt::Translations translations(quaybolt::Settings::startupLanguage());
    QApplication::setApplicationDisplayName(quaybolt::Text::tr("栈跃"));
    QApplication::setOrganizationName("Quaybolt");
    QApplication::setDesktopFileName("quaybolt");
    QApplication::setWindowIcon(quaybolt::Theme::icon("brand"));
    QApplication::setStyle(QStyleFactory::create("Fusion"));

    qRegisterMetaType<quaybolt::VerifyReport>("quaybolt::VerifyReport");
    qRegisterMetaType<quaybolt::DownloadResult>("quaybolt::DownloadResult");
    qRegisterMetaType<quaybolt::InstallResult>("quaybolt::InstallResult");

    quaybolt::MainWindow window;
    window.show();

    // 按冒烟测试流程操作界面并截图。
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.contains("--ui-smoke")) {
        QString outputDir;
        const int index = arguments.indexOf("--ui-smoke");
        if (index + 1 < arguments.size() && !arguments[index + 1].startsWith("--")) {
            outputDir = arguments[index + 1];
        }
        const bool withLaunch = arguments.contains("--with-launch");
        QTimer::singleShot(800, &window, [&window, outputDir, withLaunch] {
            window.runUiSmoke(outputDir, withLaunch);
        });
    }
    return app.exec();
}
