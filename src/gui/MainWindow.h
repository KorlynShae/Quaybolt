#pragma once

#include <QMainWindow>
#include <functional>
#include <vector>

#include "Catalog.h"
#include "Components.h"
#include "Download.h"
#include "GameDownload.h"
#include "GameProcess.h"
#include "InstallationState.h"
#include "Settings.h"
#include "Verify.h"
#include "VoicePacks.h"

class QPushButton;
class QStackedWidget;
class QThread;
class QTimer;

namespace quaybolt {

class GameContextLabel;
class GameBackdrop;
class GamePage;
class LibraryPage;
class SettingsPage;
class LogPanel;
class TaskPanel;

// 主窗口：游戏库、游戏配置页、设置页与顶栏任务面板。
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // 开发/验收用：按脚本驱动真实界面流程并截图，不依赖窗口管理器。
    void runUiSmoke(const QString& outputDir, bool withLaunch);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    QString activeLanguage_;
    void uninstallGame();
    void manageVoices();
    void removeVoice(const VoicePack& pack);
    VoiceRemoval* removal_ = nullptr;
    enum class TaskKind { None, VoiceDelete, Verify, Download, Install, Version, GameDownload };

    void setupUi();
    void refreshLibrary();
    void openGame(const QString& gameId);
    void showLibrary();
    void showSettings();

    GameAction refreshGameAction();
    void updateExecutableStatus();
    void writeBackFromPage();
    void saveSettings();

    void startVerify(bool official = false);
    void clearTaskPointers();
    void startVersionCheck();
    void scheduleAutoCheck();
    void cancelAutoCheck();
    void runAutoCheck();
    void displayVersion(const struct VersionInfo& info);
    void startGameDownload(const QString& category, bool preload = false);
    void installRecommendedComponent(quaybolt::ComponentKind kind);
    void cancelCurrentTask();
    void startLaunch();
    void stopLaunch();
    void refreshLaunchLog();

    void browseInstallDir(bool importMode);
    void browseLibraryRoot();
    void changeComponent(const struct ComponentChange& change);

    void saveSettingsPage();
    void installFromUrl(ComponentKind kind, const QString& url, const QString& sha256, const QString& version);
    void installFromFile(ComponentKind kind, const QString& path, const QString& sha256, const QString& version);
    void beginDownload(ComponentKind kind, const QString& url, const QString& sha256, const QString& version);
    void beginInstall(ComponentKind kind, const QString& archive, const QString& sha256, const QString& version);
    void finishInstall(ComponentKind kind, const InstallResult& result);

    void setTaskProgress(int percent);
    void setTaskStatus(const QString& text, bool error = false);
    void appendTaskLog(const QString& line);
    void endTask();

    Settings settings_;
    QStackedWidget* stack_ = nullptr;
    LibraryPage* libraryPage_ = nullptr;
    void updateGameContext();
    GameContextLabel* gameContext_ = nullptr;
    GameBackdrop* backdrop_ = nullptr;
    GamePage* gamePage_ = nullptr;
    SettingsPage* settingsPage_ = nullptr;
    LogPanel* logPanel_ = nullptr;
    void positionOverlay();
    void toggleOverlay(QPushButton* button, QWidget* panel, bool open);
    QWidget* overlay_ = nullptr;
    QPushButton* overlayButton_ = nullptr;
    int settingsOrigin_ = 0;
    void updateHeaderActions();
    QPushButton* tasksButton_ = nullptr;
    QPushButton* logsButton_ = nullptr;
    QPushButton* settingsButton_ = nullptr;
    QString taskIndicator_;
    TaskPanel* taskPanel_ = nullptr;
    QMap<QString, GameProcess*> processes_;
    GameProcess* currentProcess() const;
    bool anyGameActive() const;
    bool currentGameActive() const;
    bool overlapsRunningGame(const QString& directory) const;
    bool canLaunchDuringTask() const;
    void updateTaskControls();
    QString taskDirectory_;
    QMap<QString, VersionInfo> preloadStates_;

    QString currentGameId_;
    InstallationState installation_;
    QString currentTarget_;
    VersionInfo currentVersion_;
    bool preloading_ = false;
    bool preparingPrefix_ = false;
    QString downloadTarget_;
    QString downloadOperation_;
    TaskKind taskKind_ = TaskKind::None;
    void startWorker(QThread* thread, QObject* worker);
    QThread* workerThread_ = nullptr;
    std::function<void()> nextTask_;
    bool closing_ = false;
    bool cancelRequested_ = false;
    Verifier* verifier_ = nullptr;
    class VersionQuery* versionQuery_ = nullptr;
    VersionQuery* autoQuery_ = nullptr;
    QThread* autoThread_ = nullptr;
    QTimer* autoTimer_ = nullptr;
    quint64 autoGeneration_ = 0;
    Downloader* downloader_ = nullptr;
    ComponentInstaller* installer_ = nullptr;
    GameDownloader* gameDownloader_ = nullptr;

    QTimer* saveTimer_ = nullptr;
    QString logFilePath_;

    QString smokeDir_;
    bool suppressConfirm_ = false;
    bool smokeDownloadProgress_ = false;
    QVector<std::function<bool()>> smokeSteps_;
    int smokeIndex_ = 0;
    int smokeTicks_ = 0;
    QTimer* smokeTimer_ = nullptr;
    void grabSmoke(const QString& name);
    void advanceSmoke();
};

}  // namespace quaybolt
