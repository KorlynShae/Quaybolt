#pragma once

#include <QWidget>

#include "Catalog.h"
#include "GameProcess.h"
#include "InstallationState.h"
#include "Settings.h"

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace quaybolt {

// 单款游戏的配置页：区服、安装路径、前缀、校验与启动。
class GamePage : public QWidget {
    Q_OBJECT
public:
    explicit GamePage(QWidget* parent = nullptr);

    void setGame(const GameDescriptor& game, const Settings& settings);
    void refreshFromSettings(const Settings& settings);

    QString gameId() const { return gameId_; }
    Region region() const;
    QString installDir() const;
    QString prefix() const;
    QString language() const;
    void setLanguage(const QString& id);
    bool gamescope() const;
    QStringList extraArgs() const;
    QString umuVersion() const;
    QString protonVersion() const;
    QMap<QString, QString> environment() const;

    void setRegion(Region region);
    void setVoicePacks(const QString& summary);
    void setVersionStatus(const QString& text, bool ok);
    void expandAdvanced();
    void showConfiguration(bool visible);
    void setInstallDir(const QString& dir);
    void setPrefix(const QString& prefix);
    void setExecutableStatus(const QString& text, bool ok);
    void setVerifyStatus(const QString& text, bool ok, bool incomplete = false);
    void setLaunchState(GameProcess::State state, const QString& summary);
    void setBusy(bool busy);
    void setPreload(const QString& version, bool complete, bool cached);
    void setPreloading(bool active);
    void setGameAction(GameAction action, bool executable);
    GameAction gameAction() const { return action_; }
    QString actionName() const;
    void setLaunchBlocked(bool blocked, const QString& reason = {});
    void setDownloadProgress(const QString& text);
    void appendStatus(const QString& text);

signals:
    void backRequested();
    void launchRequested();
    void stopRequested();
    void verifyRequested(bool official);
    void downloadRequested();
    void preloadRequested();
    void clearPreloadRequested();
    void manageVoicesRequested();
    void browseInstallDirRequested();
    void importRequested();
    void uninstallRequested();
    void contentChanged();
    void versionCheckRequested();
    void installTargetChanged();

private:
    void setComponentVersions(const Settings& settings, const GameConfig* config);
    void loadRegion(Region region);

public:
    // 当前页面上两个区服的完整配置（含尚未写回设置文件的修改）。
    QMap<QString, RegionConfig> allRegions() const;

private:
    void resizeEvent(QResizeEvent* event) override;
    void saveRegion(Region region);

    QString gameId_;
    const GameDescriptor* game_ = nullptr;

    QWidget* configuration_ = nullptr;
    QWidget* launcher_ = nullptr;
    QPushButton* configure_ = nullptr;
    QLabel* title_ = nullptr;
    QBoxLayout* regionStatus_ = nullptr;
    QComboBox* regionBox_ = nullptr;
    QLineEdit* pathEdit_ = nullptr;
    QLineEdit* prefixEdit_ = nullptr;
    QString language_;
    QLabel* executableStatus_ = nullptr;
    QLabel* verifyStatus_ = nullptr;
    QLabel* launchStatus_ = nullptr;
    QLabel* voicePacks_ = nullptr;
    QLabel* versionStatus_ = nullptr;
    QLabel* downloadStatus_ = nullptr;
    QCheckBox* gamescopeBox_ = nullptr;
    bool gamescopeAvailable_ = false;
    bool cursorPreference_ = true;
    QComboBox* umuVersionBox_ = nullptr;
    QComboBox* protonVersionBox_ = nullptr;
    QLineEdit* argsEdit_ = nullptr;
    QPlainTextEdit* envEdit_ = nullptr;
    QGroupBox* advanced_ = nullptr;
    QPushButton* preloadButton_ = nullptr;
    QPushButton* clearPreload_ = nullptr;
    bool preloading_ = false;
    bool cached_ = false;
    QString upcoming_;
    QPushButton* primaryButton_ = nullptr;
    QPushButton* voiceButton_ = nullptr;
    QPushButton* checkButton_ = nullptr;
    QPushButton* verifyButton_ = nullptr;
    QPushButton* browseButton_ = nullptr;
    QPushButton* importButton_ = nullptr;
    QPushButton* uninstallButton_ = nullptr;

    QMap<QString, RegionConfig> pendingRegions_;
    Region shownRegion_ = Region::China;
    QMap<QString, QString> pendingEnv_;
    QStringList pendingArgs_;
    bool updating_ = false;
    GameAction action_ = GameAction::InvalidPath;
    bool executable_ = false;
    QPushButton* fallbackRepair_ = nullptr;
    bool verificationIncomplete_ = false;
    bool busy_ = false;
    bool launchBlocked_ = false;
    GameProcess::State lastState_ = GameProcess::State::Idle;
};

}  // namespace quaybolt
