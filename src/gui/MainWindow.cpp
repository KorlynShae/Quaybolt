#include "GameBackdrop.h"
#include "Language.h"
#include "GamePatch.h"
#include <utility>
#include "MainWindow.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <filesystem>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMessageBox>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QStackedWidget>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include "GamePage.h"
#include "Library.h"
#include "GameDirectoryLock.h"
#include "LibraryPage.h"
#include "Paths.h"
#include "WinePrefix.h"
#include <QProgressDialog>
#include <memory>
#include "SettingsPage.h"
#include "TaskPanel.h"
#include "VersionQuery.h"
#include "UpdateTransaction.h"
#include "VoicePacks.h"
#include "Theme.h"

namespace quaybolt {

class GameContextLabel final : public QLabel {
public:
    using QLabel::QLabel;
    void setContext(const QString& game, const QString& region) {
        compact_ = region;
        full_ = region + "   ·   " + game;
        setToolTip(full_);
        setAccessibleName(full_);
        updateLabel();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        updateLabel();
    }

private:
    void updateLabel() {
        setText(fontMetrics().horizontalAdvance(full_) <= contentsRect().width() ? full_ : compact_);
    }
    QString compact_, full_;
};

namespace {

bool directoriesOverlap(const QString& a, const QString& b) {
    return a == b || a.startsWith(b + '/') || b.startsWith(a + '/');
}

QString issueKindText(int kind) {
    switch (static_cast<VerifyIssue::Kind>(kind)) {
        case VerifyIssue::Kind::Missing: return Text::tr("缺失");
        case VerifyIssue::Kind::SizeMismatch: return Text::tr("大小不符");
        case VerifyIssue::Kind::HashMismatch: return Text::tr("哈希不符");
        case VerifyIssue::Kind::Unreadable: return Text::tr("无法读取");
    }
    return Text::tr("问题");
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    QString warning;
    settings_ = Settings::load(&warning);
    discoverLibraryGames(settings_);
    activeLanguage_ = resolveLanguage(settings_.uiLanguage);

    for (const auto& game : games()) {
        for (const auto region : {Region::China, Region::Global}) {
            auto* process = new GameProcess(this);
            const auto key = game.id + "_" + regionId(region);
            process->setObjectName(key);
            processes_.insert(key, process);
            connect(process, &GameProcess::stateChanged, this, [this, process](GameProcess::State state) {
                if (process != currentProcess()) {
                    if (!process->isActive() && !closing_ && !currentGameId_.isEmpty()) refreshGameAction();
                    return;
                }
                if (state == GameProcess::State::Starting) {
                    logFilePath_.clear();
                    if (logPanel_->launchLogOpen()) refreshLaunchLog();
                }
                gamePage_->setLaunchState(state, process->summary());
            });
            connect(process, &GameProcess::logWritten, this, [this, process](const QString& line) {
                if (!logFilePath_.isEmpty() && logFilePath_ == process->logPath())
                    logPanel_->appendLaunchLog(line);
            });
            connect(process, &GameProcess::finished, this, [this] {
                if (closing_) QTimer::singleShot(0, this, &QWidget::close);
            });
        }
    }

    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(400);
    connect(saveTimer_, &QTimer::timeout, this, [this] { saveSettings(); });

    setupUi();
    refreshLibrary();
    connect(backdrop_, &GameBackdrop::imageAvailable, libraryPage_, &LibraryPage::setArtwork);
    backdrop_->loadAtStartup(activeLanguage_, settings_.gameProxy);
    if (!warning.isEmpty()) taskPanel_->setStatus(warning + Text::tr("。自动保存已暂停，手动保存设置会备份原文件。"), true);
    else if (!componentAvailable(ComponentKind::Umu, settings_.umu.path) ||
             !componentAvailable(ComponentKind::Proton, settings_.proton.path))
        taskPanel_->setStatus(Text::tr("请在「启动器设置 → 兼容组件」中添加或安装 UMU 和 DW-Proton。"), true);
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    // 程序直接退出事件循环时可能没有 closeEvent，后台检查仍需回收。
    if (autoThread_) {
        cancelAutoCheck();
        autoThread_->quit();
        autoThread_->wait();
    }
}

void MainWindow::toggleOverlay(QPushButton* button, QWidget* panel, bool open) {
    if (!open) {
        panel->hide();
        if (panel == overlay_) {
            qApp->removeEventFilter(this);
            overlay_ = nullptr;
            overlayButton_ = nullptr;
        }
        return;
    }
    if (overlayButton_ && overlayButton_ != button) overlayButton_->setChecked(false);
    overlay_ = panel;
    overlayButton_ = button;
    panel->show();
    panel->raise();
    positionOverlay();
    qApp->installEventFilter(this);
    if (logPanel_->launchLogOpen()) refreshLaunchLog();
}

void MainWindow::positionOverlay() {
    if (!overlay_) return;
    const QRect page = stack_->geometry();
    const bool log = overlay_ == logPanel_;
    const int width = qBound(1, page.width() - 24, log ? 740 : 580);
    auto* layout = overlay_->layout();
    const int height = log ? qMin(320, page.height() / 2)
                           : layout->hasHeightForWidth() ? layout->totalHeightForWidth(width)
                                                       : overlay_->sizeHint().height();
    const int right = overlayButton_->mapTo(centralWidget(), overlayButton_->rect().center()).x() + width / 2;
    overlay_->setGeometry(qMax(12, qMin(right, page.right() - 12) - width),
                          page.top() + 8, width, height);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (!overlay_) return QMainWindow::eventFilter(watched, event);
    if ((event->type() == QEvent::LayoutRequest && watched == overlay_) ||
        (event->type() == QEvent::Resize && watched == stack_)) {
        positionOverlay();
    } else if (event->type() == QEvent::MouseButtonPress) {
        const auto point = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
        if (!overlay_->rect().contains(overlay_->mapFromGlobal(point)) &&
            !overlayButton_->rect().contains(overlayButton_->mapFromGlobal(point)))
            overlayButton_->setChecked(false);
    } else if (event->type() == QEvent::ShortcutOverride && isActiveWindow() &&
               static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        event->accept();
        return true;
    } else if (event->type() == QEvent::KeyPress && isActiveWindow() &&
               static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        overlayButton_->setChecked(false);
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    updateHeaderActions();
}

void MainWindow::updateHeaderActions() {
    const bool compact = width() < 820;
    QString task = compact ? QString() : Text::tr("任务");
    if (!taskIndicator_.isEmpty()) {
        if (!task.isEmpty()) task += "  ";
        task += taskIndicator_;
    }
    tasksButton_->setText(task);
    logsButton_->setText(compact ? QString() : Text::tr("日志"));
    settingsButton_->setText(compact ? QString() : Text::tr("启动器设置"));
}

void MainWindow::setupUi() {
    setWindowTitle(Text::tr("栈跃 · Quaybolt"));
    resize(1180, 820);

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // 顶栏
    auto* header = new QFrame(central);
    header->setObjectName("header");
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(24, 13, 24, 13);
    headerLayout->setSpacing(8);
    auto* theme = new Theme(this);
    theme->select(settings_.theme);
    const auto icon = Theme::icon("brand");
    auto* symbol = new QLabel(header);
    symbol->setPixmap(icon.pixmap(QSize(32, 32), devicePixelRatioF()));
    headerLayout->addWidget(symbol);
    auto* brand = new QLabel(Text::tr("栈跃"), header);
    brand->setObjectName("brand");
    headerLayout->addWidget(brand);
    auto* wordmark = new QLabel("Quaybolt", header);
    wordmark->setObjectName("wordmark");
    wordmark->setVisible(brand->text() != wordmark->text());
    headerLayout->addWidget(wordmark);
    headerLayout->addSpacing(8);
    auto* libraryButton = new QPushButton(Text::tr("游戏库"), header);
    tasksButton_ = new QPushButton(Theme::icon("tasks"), Text::tr("任务"), header);
    tasksButton_->setObjectName("openTasks");
    logsButton_ = new QPushButton(Theme::icon("logs"), Text::tr("日志"), header);
    logsButton_->setObjectName("openLogs");
    settingsButton_ = new QPushButton(Theme::icon("settings"), Text::tr("启动器设置"), header);
    settingsButton_->setObjectName("openSettings");
    for (auto* button : {libraryButton, tasksButton_, logsButton_, settingsButton_}) {
        button->setAccessibleName(button->text());
        button->setToolTip(button->text());
        button->setFlat(true);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
    }
    libraryButton->setChecked(true);
    libraryButton->setObjectName("openLibrary");
    headerLayout->addWidget(libraryButton);
    gameContext_ = new GameContextLabel(header);
    gameContext_->setObjectName("muted");
    gameContext_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    gameContext_->hide();
    headerLayout->addWidget(gameContext_, 1);
    headerLayout->addStretch();
    headerLayout->addWidget(tasksButton_);
    headerLayout->addWidget(logsButton_);
    headerLayout->addWidget(settingsButton_);
    layout->addWidget(header);
    taskPanel_ = new TaskPanel(central);
    // 面板是 central 的浮层，不参与主页面的尺寸分配。
    connect(taskPanel_, &TaskPanel::summaryChanged, this,
            [this](const QString& indicator, const QString& detail, bool error) {
        tasksButton_->setToolTip(detail.toHtmlEscaped());
        tasksButton_->setAccessibleDescription(detail);
        Theme::tone(tasksButton_, error ? "bad" : "");
        if (taskIndicator_ != indicator) {
            taskIndicator_ = indicator;
            updateHeaderActions();
        }
    });
    logPanel_ = new LogPanel(central);
    connect(tasksButton_, &QPushButton::toggled, this, [this](bool open) {
        toggleOverlay(tasksButton_, taskPanel_, open);
    });
    connect(logsButton_, &QPushButton::toggled, this, [this](bool open) {
        toggleOverlay(logsButton_, logPanel_, open);
    });
    connect(logPanel_, &LogPanel::collapseRequested, this, [this] { logsButton_->setChecked(false); });

    // 页面
    stack_ = new QStackedWidget(central);
    connect(stack_, &QStackedWidget::currentChanged, this, [this, libraryButton](int page) {
        gameContext_->setVisible(page == 1);
        libraryButton->setChecked(page != 2);
        settingsButton_->setChecked(page == 2);
    });
    auto* navigation = new QButtonGroup(header);
    navigation->addButton(libraryButton);
    navigation->addButton(settingsButton_);

    auto* libraryScroll = new QScrollArea(stack_);
    libraryScroll->setWidgetResizable(true);
    libraryPage_ = new LibraryPage(libraryScroll);
    libraryScroll->setWidget(libraryPage_);
    libraryScroll->setFrameShape(QFrame::NoFrame);

    backdrop_ = new GameBackdrop(stack_);
    backdrop_->setWidgetResizable(true);
    gamePage_ = new GamePage(backdrop_);
    backdrop_->setWidget(gamePage_);
    gamePage_->setAutoFillBackground(false);
    backdrop_->setFrameShape(QFrame::NoFrame);

    auto* settingsScroll = new QScrollArea(stack_);
    settingsScroll->setWidgetResizable(true);
    settingsPage_ = new SettingsPage(settingsScroll);
    settingsScroll->setWidget(settingsPage_);
    settingsScroll->setFrameShape(QFrame::NoFrame);

    stack_->addWidget(libraryScroll);
    stack_->addWidget(backdrop_);
    stack_->addWidget(settingsScroll);
    layout->addWidget(stack_, 1);

    setCentralWidget(central);

    // 信号
    connect(libraryButton, &QPushButton::clicked, this, &MainWindow::showLibrary);
    connect(settingsButton_, &QPushButton::clicked, this, &MainWindow::showSettings);
    connect(settingsPage_, &SettingsPage::backRequested, this, [this] {
        if (settingsOrigin_ == 1) {
            stack_->setCurrentIndex(1);
            scheduleAutoCheck();
        } else {
            showLibrary();
        }
    });
    connect(settingsPage_, &SettingsPage::languageSelected, this, [this](const QString& id) {
        settings_.uiLanguage = id;
        saveSettings();
    });
    connect(settingsPage_, &SettingsPage::themeSelected, this, [this, theme](const QString& id) {
        settings_.theme = id;
        theme->select(id);
        saveSettings();
    });
    connect(libraryPage_, &LibraryPage::gameActivated, this, &MainWindow::openGame);
    connect(gamePage_, &GamePage::backRequested, this, &MainWindow::showLibrary);
    connect(gamePage_, &GamePage::contentChanged, this, &MainWindow::writeBackFromPage);
    connect(gamePage_, &GamePage::browseInstallDirRequested, this, [this] { browseInstallDir(false); });
    connect(gamePage_, &GamePage::uninstallRequested, this, &MainWindow::uninstallGame);
    connect(gamePage_, &GamePage::importRequested, this, [this] { browseInstallDir(true); });
    connect(gamePage_, &GamePage::launchRequested, this, &MainWindow::startLaunch);
    connect(gamePage_, &GamePage::stopRequested, this, &MainWindow::stopLaunch);
    connect(gamePage_, &GamePage::verifyRequested, this, &MainWindow::startVerify);
    autoTimer_ = new QTimer(this);
    autoTimer_->setSingleShot(true);
    autoTimer_->setInterval(600);
    connect(autoTimer_, &QTimer::timeout, this, &MainWindow::runAutoCheck);
    auto* releaseTimer = new QTimer(this);
    connect(releaseTimer, &QTimer::timeout, this, [this] {
        if (!currentVersion_.upcoming.isEmpty() && taskKind_ == TaskKind::None && !autoThread_) runAutoCheck();
    });
    releaseTimer->start(10 * 60 * 1000);
    connect(gamePage_, &GamePage::installTargetChanged, this, &MainWindow::scheduleAutoCheck);
    connect(gamePage_, &GamePage::versionCheckRequested, this, &MainWindow::startVersionCheck);
    connect(gamePage_, &GamePage::preloadRequested, this, [this] { startGameDownload("game", true); });
    connect(gamePage_, &GamePage::clearPreloadRequested, this, [this] {
        if (taskKind_ != TaskKind::None) return;
        const auto cache = patchCache(currentGameId_, gamePage_->region(), gamePage_->installDir());
        if (QMessageBox::question(this, Text::tr("清理预下载"), Text::tr("删除已缓存的补丁和下载断点？游戏文件会保留。"),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
        if (clearPatchCache(cache)) {
            currentVersion_.preloaded = false;
            if (!currentVersion_.upcoming.isEmpty()) preloadStates_.insert(currentTarget_, currentVersion_);
            gamePage_->setPreload(currentVersion_.upcoming, false, false);
            gamePage_->setDownloadProgress(Text::tr("已清理预下载缓存"));
        } else gamePage_->setDownloadProgress(Text::tr("无法清理缓存，请确认没有任务正在使用"));
    });
    connect(gamePage_, &GamePage::downloadRequested, this, [this] { startGameDownload("game"); });
    connect(gamePage_, &GamePage::manageVoicesRequested, this, &MainWindow::manageVoices);
    connect(gamePage_, &GamePage::installTargetChanged, this, &MainWindow::updateExecutableStatus);
    connect(taskPanel_, &TaskPanel::logMessage, logPanel_, &LogPanel::appendLog);
    connect(logPanel_, &LogPanel::launchLogRequested, this, &MainWindow::refreshLaunchLog);
    connect(gamePage_, &GamePage::installTargetChanged, this, [this] {
        if (logPanel_->launchLogOpen()) refreshLaunchLog();
    });
    connect(taskPanel_, &TaskPanel::pauseRequested, this, [this](bool paused) {
        if (gameDownloader_) gameDownloader_->setPaused(paused);
    });
    connect(taskPanel_, &TaskPanel::limitChanged, this, [this](qint64 rate) {
        if (gameDownloader_) gameDownloader_->setRateLimit(rate);
    });
    connect(taskPanel_, &TaskPanel::cancelRequested, this, &MainWindow::cancelCurrentTask);

    connect(settingsPage_, &SettingsPage::saveRequested, this, &MainWindow::saveSettingsPage);
    connect(settingsPage_, &SettingsPage::libraryBrowseRequested, this, &MainWindow::browseLibraryRoot);
    connect(settingsPage_, &SettingsPage::componentChangeRequested, this, &MainWindow::changeComponent);
    connect(settingsPage_, &SettingsPage::installFromUrlRequested, this, &MainWindow::installFromUrl);
    connect(settingsPage_, &SettingsPage::installFromFileRequested, this, &MainWindow::installFromFile);
    connect(settingsPage_, &SettingsPage::installRecommendedRequested, this,
            &MainWindow::installRecommendedComponent);

    settingsPage_->setSettings(settings_);
    gamePage_->setBusy(false);
}

void MainWindow::refreshLibrary() { libraryPage_->refresh(settings_); }

void MainWindow::showLibrary() {
    writeBackFromPage();
    refreshLibrary();
    stack_->setCurrentIndex(0);
}

void MainWindow::showSettings() {
    if (stack_->currentIndex() == 2) return;
    settingsOrigin_ = stack_->currentIndex();
    writeBackFromPage();
    settingsPage_->setSettings(settings_);
    stack_->setCurrentIndex(2);
}

GameProcess* MainWindow::currentProcess() const {
    if (currentGameId_.isEmpty()) return nullptr;
    return processes_.value(currentGameId_ + "_" + regionId(gamePage_->region()));
}

bool MainWindow::anyGameActive() const {
    for (auto* process : processes_)
        if (process->isActive()) return true;
    return false;
}

bool MainWindow::currentGameActive() const {
    const auto* process = currentProcess();
    return process && process->isActive();
}

bool MainWindow::overlapsRunningGame(const QString& directory) const {
    if (directory.isEmpty()) return false;
    if (!anyGameActive()) return false;
    // 下载目标可能尚未创建，先解析已有父目录中的软链接。
    std::error_code error;
    const auto resolved = std::filesystem::weakly_canonical(QFile::encodeName(directory).constData(), error);
    if (error) return true;
    const auto path = QFile::decodeName(resolved.c_str());
    for (const auto* process : processes_) {
        if (process->isActive() && process != currentProcess() &&
            directoriesOverlap(path, QDir(process->workingDirectory()).canonicalPath())) return true;
    }
    return false;
}

bool MainWindow::canLaunchDuringTask() const {
    // 预下载只写缓存。其他游戏任务按真实目录隔离，组件安装仍需独占。
    if (taskKind_ == TaskKind::None || preloading_) return true;
    if (taskKind_ == TaskKind::GameDownload && currentTarget_ == downloadTarget_) return false;
    if (taskDirectory_.isEmpty()) return false;
    const auto dir = QDir(gamePage_->installDir()).canonicalPath();
    return !dir.isEmpty() && !directoriesOverlap(dir, taskDirectory_);
}

void MainWindow::updateTaskControls() {
    gamePage_->setBusy(taskKind_ != TaskKind::None, canLaunchDuringTask());
}

void MainWindow::openGame(const QString& gameId) {
    const GameDescriptor* game = findGame(gameId);
    if (game == nullptr) return;
    currentGameId_ = gameId;
    gamePage_->setGame(*game, settings_);
    gamePage_->setVerifyStatus(Text::tr("尚未校验"), false);
    updateTaskControls();
    gamePage_->showConfiguration(false);
    updateGameContext();
    stack_->setCurrentIndex(1);
}

void MainWindow::updateGameContext() {
    const auto* game = findGame(currentGameId_);
    if (!game) return;
    const auto region = gamePage_->region();
    gameContext_->setContext(game->displayName, regionDisplayName(region));
    backdrop_->select(currentGameId_, region);
}

GameAction MainWindow::refreshGameAction() {
    const auto* game = findGame(currentGameId_);
    const auto region = gamePage_->region();
    const auto dir = gamePage_->installDir();
    const auto key = InstallationState::key(currentGameId_, region, dir);
    if (key != currentTarget_) {
        currentTarget_ = key;
        if (const auto* process = currentProcess())
            gamePage_->setLaunchState(process->state(), process->summary());
        currentVersion_ = preloadStates_.value(key);
        const QDir cache(patchCache(currentGameId_, region, dir));
        const bool cached = cache.exists() && !cache.isEmpty();
        if (!QFileInfo(cache.filePath("complete")).isFile()) currentVersion_.preloaded = false;
        gamePage_->setPreload(currentVersion_.upcoming, currentVersion_.preloaded, cached);
    }
    updateTaskControls();
    gamePage_->setOperationText(currentTarget_ == downloadTarget_ ? downloadOperation_ : QString());
    gamePage_->setPreloading(preloading_ && currentTarget_ == downloadTarget_);
    auto invalid = [this](const QString& reason) {
        gamePage_->setGameAction(GameAction::InvalidPath, false);
        gamePage_->setExecutableStatus(reason, false);
        return GameAction::InvalidPath;
    };
    if (!game || dir.isEmpty()) return invalid(Text::tr("未选择安装路径"));
    if (!QDir::isAbsolutePath(dir) || QDir::cleanPath(dir) == "/" || QDir(dir).canonicalPath() == "/")
        return invalid(Text::tr("请选择游戏专用目录"));
    if (overlapsRunningGame(dir)) return invalid(Text::tr("游戏目录正由其他栈跃任务使用：") + dir);
    if (QFileInfo::exists(dir) && !QFileInfo(dir).isDir()) return invalid(Text::tr("路径被文件占用"));
    const QString exe = game->executableFor(region);
    for (const auto& other : games()) {
        for (const auto& name : {other.chinaExe, other.globalExe}) {
            if (name != exe && QFileInfo(dir + "/" + name).isFile())
                return invalid(Text::tr("目录中有 ") + name + Text::tr("，请检查游戏和区服"));
        }
    }
    const QFileInfo entry(dir + "/" + exe);
    if (entry.exists() && !entry.isFile()) return invalid(exe + Text::tr(" 被其他文件类型占用"));
    const bool installed = entry.isFile() && entry.size() > 0;
    const bool interrupted = hasPendingUpdate(dir);
    const bool partial = !installed && (entry.isFile() || QFileInfo(dir + "/pkg_version").isFile());
    const auto action = installation_.action(currentTarget_, installed, interrupted || partial);
    gamePage_->setGameAction(action, installed);
    if (interrupted) gamePage_->setExecutableStatus(Text::tr("上次替换未完成，请修复"), false);
    else if (action == GameAction::Repair) gamePage_->setExecutableStatus(Text::tr("文件需要修复"), false);
    else if (action == GameAction::Update) gamePage_->setExecutableStatus(Text::tr("需要更新"), false);
    else if (installed) gamePage_->setExecutableStatus(Text::tr("游戏已就绪"), true);
    else gamePage_->setExecutableStatus(QFileInfo(dir).isDir() ? Text::tr("尚未安装") : Text::tr("尚未安装，下载时将创建目录"), false);
    return action;
}

void MainWindow::updateExecutableStatus() {
    const auto* game = findGame(currentGameId_);
    const auto region = gamePage_->region();
    const auto dir = gamePage_->installDir();
    if (!game || refreshGameAction() == GameAction::InvalidPath ||
        !QFileInfo(dir + "/" + game->executableFor(region)).isFile()) {
        const auto voice = game && gamePage_->gameAction() == GameAction::Download
            ? initialVoiceForInstall(*game, region, dir, voiceForLanguage(activeLanguage_)) : QString();
        gamePage_->setVoicePacks(voice.isEmpty() ? Text::tr("未检测到")
            : Text::tr("首次安装将下载%1语音包").arg(voiceName(voice)));
        return;
    }
    const auto packs = detectVoicePacks(*game, region, dir);
    QStringList names;
    for (const auto& pack : packs)
        names << pack.name + (pack.id == gamePage_->language() ? Text::tr("（首选）") : "");
    gamePage_->setVoicePacks(names.isEmpty() ? Text::tr("未检测到") : names.join("、"));
}

void MainWindow::writeBackFromPage() {
    if (currentGameId_.isEmpty()) return;
    const GameDescriptor* game = findGame(currentGameId_);
    if (game == nullptr) return;

    GameConfig& config = settings_.game(currentGameId_);
    const bool regionChanged = config.region != gamePage_->region();
    config.region = gamePage_->region();
    config.regions = gamePage_->allRegions();
    config.extraArgs = gamePage_->extraArgs();
    config.environment = gamePage_->environment();
    config.gamescope = gamePage_->gamescope();
    config.umuVersion = gamePage_->umuVersion();
    config.protonVersion = gamePage_->protonVersion();
    if (regionChanged) {
        updateGameContext();
        saveSettings();
    } else saveTimer_->start();
}

void MainWindow::saveSettings() {
    if (settings_.recoveryRequired) return;
    QString error;
    if (!settings_.save(&error)) {
        taskPanel_->setStatus(error, true);
        return;
    }
}

void MainWindow::startVerify(bool official) {
    if (taskKind_ != TaskKind::None) return;
    if (currentGameActive() || overlapsRunningGame(gamePage_->installDir())) {
        gamePage_->setVerifyStatus(Text::tr("游戏运行中，停止后再校验"), false);
        return;
    }
    writeBackFromPage();
    if (currentGameId_.isEmpty()) return;
    const GameDescriptor* game = findGame(currentGameId_);
    const QString dir = gamePage_->installDir();
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
        gamePage_->setVerifyStatus(Text::tr("请先选择安装路径"), false);
        return;
    }

    const auto target = currentTarget_;
    const auto title = game->displayName + " · " + regionDisplayName(gamePage_->region());
    taskKind_ = TaskKind::Verify;
    taskPanel_->begin(Text::tr("校验 ") + game->displayName, false);
    taskPanel_->setStatus(Text::tr("准备校验…"));
    gamePage_->setVerifyStatus(Text::tr("校验中…"), false);

    QThread* thread = new QThread(this);
    const auto voiceSummary = voicePackSummary(detectVoicePacks(*game, gamePage_->region(), dir));
    appendTaskLog(QString("%1 · %2 · %3").arg(regionDisplayName(gamePage_->region()),
        official ? Text::tr("官方清单（含已安装语音）") : Text::tr("本地 pkg_version（本体）"), dir));
    appendTaskLog(Text::tr("已检测到语音：") + voiceSummary);
    verifier_ = new Verifier(dir, QString(), voiceSummary);
    if (official) {
        verifier_->useOfficialManifest(currentGameId_, gamePage_->region(), settings_.gameProxy);
        taskPanel_->setStatus(Text::tr("正在获取游戏与已安装语音包的官方清单…"));
    } else {
        verifier_->setLocalTarget(*game, gamePage_->region());
    }
    verifier_->moveToThread(thread);

    connect(thread, &QThread::started, verifier_, &Verifier::run);
    connect(verifier_, &Verifier::log, this, &MainWindow::appendTaskLog);
    connect(verifier_, &Verifier::progress, this,
            [this](int checked, int total, qint64 bytesChecked, qint64 bytesTotal) {
                if (total <= 0) return;
                setTaskProgress(static_cast<int>(checked * 100 / total));
                setTaskStatus(Text::tr("校验中 %1/%2（%3/%4 MiB）")
                                  .arg(checked)
                                  .arg(total)
                                  .arg(bytesChecked / (1024 * 1024))
                                  .arg(bytesTotal / (1024 * 1024)));
            });
    connect(verifier_, &Verifier::finished, this, [this, thread, official, target, title](const VerifyReport& report) {
        QString text = report.statusText;
        if (!report.error.isEmpty()) text += "：" + report.error;
        const bool ok = report.status == VerifyReport::Status::Passed;
        installation_.verified(target, report, official);
        if (currentTarget_ == target) {
            refreshGameAction();
            gamePage_->setVerifyStatus(text + QString("（%1/%2）").arg(report.checked).arg(report.total), ok,
                                       report.status == VerifyReport::Status::Incomplete);
        }
        taskPanel_->setStatus(text, !ok && report.status != VerifyReport::Status::Canceled);
        appendTaskLog(Text::tr("校验结果：%1，清单 %2（版本 %3）")
                          .arg(text, report.manifestSource, report.version));
        appendTaskLog(Text::tr("缺失 %1，大小不符 %2，哈希不符 %3，无法读取 %4")
                          .arg(report.missing)
                          .arg(report.sizeMismatch)
                          .arg(report.hashMismatch)
                          .arg(report.unreadable));
        for (const auto& issue : report.issues.mid(0, 100)) {
            appendTaskLog(QString("[%1] %2").arg(issueKindText(static_cast<int>(issue.kind)), issue.path));
        }
        const auto hidden = report.issuesTruncated + std::max<qsizetype>(0, report.issues.size() - 100);
        if (hidden) appendTaskLog(Text::tr("…另有 %1 条").arg(hidden));
        for (const auto& note : report.notes) appendTaskLog(Text::tr("备注：") + note);
        if (!closing_ && report.status == VerifyReport::Status::Problems) {
            const auto summary = (Text::tr("%1\n缺失 %2 个，大小不符 %3 个，哈希不符 %4 个，无法读取 %5 个。") +
                                         Text::tr("\n请在游戏页点击「修复」。确认计划后才会下载。"))
                .arg(title).arg(report.missing).arg(report.sizeMismatch).arg(report.hashMismatch).arg(report.unreadable);
            auto* warning = new QMessageBox(QMessageBox::Warning, Text::tr("游戏文件需要修复"), summary,
                                            QMessageBox::Ok, this);
            warning->setAttribute(Qt::WA_DeleteOnClose);
            warning->open();
        }
        verifier_ = nullptr;
        thread->quit();
    });
    startWorker(thread, verifier_);
}

void MainWindow::cancelCurrentTask() {
    cancelRequested_ = true;
    switch (taskKind_) {
        case TaskKind::VoiceDelete:
            if (removal_) removal_->requestCancel();
            setTaskStatus(Text::tr("正在取消删除…"));
            break;
        case TaskKind::Verify:
            if (verifier_ != nullptr) verifier_->requestCancel();
            setTaskStatus(Text::tr("正在取消校验…"));
            break;
        case TaskKind::Download:
            if (downloader_ != nullptr) downloader_->requestCancel();
            setTaskStatus(Text::tr("正在取消下载…"));
            break;
        case TaskKind::Install:
            if (installer_ != nullptr) installer_->requestCancel();
            setTaskStatus(Text::tr("正在取消安装…"));
            break;
        case TaskKind::Version:
            if (versionQuery_ != nullptr) versionQuery_->requestCancel();
            setTaskStatus(Text::tr("正在取消版本查询…"));
            break;
        case TaskKind::GameDownload:
            if (gameDownloader_ != nullptr) gameDownloader_->requestCancel();
            setTaskStatus(Text::tr("正在取消下载…"));
            break;
        case TaskKind::None:
            break;
    }
}

void MainWindow::cancelAutoCheck() {
    ++autoGeneration_;
    autoTimer_->stop();
    if (autoQuery_) autoQuery_->requestCancel();
}

void MainWindow::scheduleAutoCheck() {
    cancelAutoCheck();
    if (!closing_) autoTimer_->start();
}

void MainWindow::displayVersion(const VersionInfo& info) {
    // 短暂断网不能抹掉已完成的预下载。开始下载时仍重新核对官方分支。
    if (info.ok) {
        currentVersion_ = info;
        if (info.upcoming.isEmpty()) preloadStates_.remove(currentTarget_);
        else preloadStates_.insert(currentTarget_, info);
    }
    const QDir cache(patchCache(currentGameId_, gamePage_->region(), gamePage_->installDir()));
    gamePage_->setPreload(currentVersion_.upcoming, currentVersion_.preloaded, cache.exists() && !cache.isEmpty());
    installation_.checkedVersion(currentTarget_, info);
    refreshGameAction();
    if (!info.ok) gamePage_->setVersionStatus(Text::tr("查询失败：") + info.error, false);
    else if (!info.updateAvailable() && info.local != info.latest)
        gamePage_->setVersionStatus(Text::tr("本地 ") + info.local, true);
    else if (info.local == info.latest) gamePage_->setVersionStatus(Text::tr("本地 %1 · 最新 %1").arg(info.local), true);
    else gamePage_->setVersionStatus(Text::tr("本地 %1 · 可更新到 %2").arg(info.local, info.latest), false);
}

// 自动检查不占用前台任务，只有已确认的更新才阻止启动。
void MainWindow::runAutoCheck() {
    if (closing_ || stack_->currentIndex() != 1) return;
    if (autoThread_ || taskKind_ == TaskKind::Version || (taskKind_ == TaskKind::GameDownload && currentTarget_ == downloadTarget_)) {
        autoTimer_->start();
        return;
    }
    const auto* game = findGame(currentGameId_);
    const auto region = gamePage_->region();
    const QString dir = gamePage_->installDir();
    if (!game || refreshGameAction() == GameAction::InvalidPath ||
        !QFileInfo(dir + "/" + game->executableFor(region)).isFile()) return;
    gamePage_->setVersionStatus(Text::tr("自动检查中…"), true);
    auto* thread = new QThread(this);
    autoThread_ = thread;
    autoQuery_ = new VersionQuery(game->id, region, dir, settings_.gameProxy);
    autoQuery_->moveToThread(thread);
    connect(thread, &QThread::started, autoQuery_, &VersionQuery::run);
    connect(autoQuery_, &VersionQuery::finished, this,
            [this, thread, generation = autoGeneration_](const VersionInfo& info) {
        if (!closing_ && generation == autoGeneration_) displayVersion(info);
        autoQuery_ = nullptr;
        thread->quit();
    });
    connect(thread, &QThread::finished, autoQuery_, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread] {
        autoThread_ = nullptr;
        thread->deleteLater();
        if (closing_) QTimer::singleShot(0, this, &QWidget::close);
    });
    thread->start();
}

void MainWindow::startVersionCheck() {
    if (taskKind_ != TaskKind::None || currentGameActive()) return;
    writeBackFromPage();
    if (currentGameId_.isEmpty()) return;
    const GameDescriptor* game = findGame(currentGameId_);
    const QString dir = gamePage_->installDir();
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
        gamePage_->setVersionStatus(Text::tr("请先选择安装路径"), false);
        return;
    }

    cancelAutoCheck();
    taskKind_ = TaskKind::Version;
    taskPanel_->begin(Text::tr("检查更新 ") + game->displayName, true);
    taskPanel_->setStatus(Text::tr("查询官方版本列表…"));
    gamePage_->setVersionStatus(Text::tr("查询中…"), true);

    const Region region = gamePage_->region();
    QThread* thread = new QThread(this);
    auto* query = new VersionQuery(game->id, region, dir, settings_.gameProxy);
    versionQuery_ = query;
    query->moveToThread(thread);
    connect(thread, &QThread::started, query, &VersionQuery::run);
    connect(query, &VersionQuery::finished, this, [this, thread, target = currentTarget_](const VersionInfo& info) {
        if (target == currentTarget_) displayVersion(info);
        else installation_.checkedVersion(target, info);
        if (!info.ok) {
            taskPanel_->setStatus(info.error, true);
        } else if (!info.updateAvailable()) {
            taskPanel_->setStatus(Text::tr("已是最新版本 ") + info.local);
        } else {
            taskPanel_->setStatus(Text::tr("有新版本：%1 → %2").arg(info.local, info.latest));
        }
        appendTaskLog(Text::tr("版本查询：代理 %1，接口 %2").arg(info.proxyNote, info.source));
        appendTaskLog(Text::tr("本地 %1，最新 %2，官方 ID %3")
                          .arg(info.local.isEmpty() ? Text::tr("未知") : info.local,
                               info.latest.isEmpty() ? Text::tr("未知") : info.latest,
                               info.gameId.isEmpty() ? Text::tr("未知") : info.gameId));
        versionQuery_ = nullptr;
        thread->quit();
    });
    startWorker(thread, query);
}

void MainWindow::installRecommendedComponent(ComponentKind kind) {
    if (taskKind_ != TaskKind::None) return;
    const ComponentRelease* release = recommendedRelease(kind);
    if (release == nullptr) {
        taskPanel_->setStatus(Text::tr("没有该组件的固定版本"), true);
        return;
    }
    appendTaskLog(Text::tr("安装固定版本：%1 %2（%3）")
                      .arg(componentKindDisplayName(kind), release->version, release->note));
    beginDownload(kind, release->url, release->sha256, release->version);
}

void MainWindow::uninstallGame() {
    if (taskKind_ != TaskKind::None || currentGameActive() || closing_) return;
    const auto* game = findGame(currentGameId_);
    if (!game || refreshGameAction() == GameAction::InvalidPath) return;
    writeBackFromPage();
    const auto region = gamePage_->region();
    const auto dir = gamePage_->installDir();
    const auto target = currentTarget_;
    const auto title = Text::tr("卸载游戏");
    auto fail = [&](const QString& reason) {
        appendTaskLog(title + " · " + reason);
        QMessageBox::warning(this, title, reason);
    };
    if (!isDedicatedGameDirectory(settings_, *game, region, dir))
        return fail(Text::tr("无法确认这是独立游戏目录。请检查游戏文件、共享路径和符号链接。"));

    GameDirectoryLock lock;
    QString error;
    if (!lock.acquire(dir, GameDirectoryLock::Mode::Uninstall, &error)) return fail(error);
    const auto name = game->displayName + " · " + regionDisplayName(region);
    const auto voices = voicePackSummary(detectVoicePacks(*game, region, dir));
    QMessageBox box(QMessageBox::Warning, title,
        Text::tr("将 %1 的整个安装目录移至回收站？\n\n%2\n\n已检测到语音：%3\n\n所有语音包、截图和其他目录内文件将一同移走。该安装的预下载缓存和文件索引会直接清除。请先备份需要保留的文件。清空回收站后才会释放游戏占用的空间。")
            .arg(name, dir, voices), QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    auto* confirm = box.addButton(Text::tr("移至回收站"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != confirm || closing_ || taskKind_ != TaskKind::None ||
        currentGameActive() || target != currentTarget_) return;
    if (!lock.matchesDirectory(dir) || !isDedicatedGameDirectory(settings_, *game, region, dir))
        return fail(Text::tr("安装目录已变化，请重新确认。"));
    // 缓存键依赖原目录的规范路径和 inode，移走前先记录。
    const auto cache = patchCache(game->id, region, dir);
    const auto index = updateStatePath(dir);
    cancelAutoCheck();
    if (!QFile::moveToTrash(dir)) {
        scheduleAutoCheck();
        return fail(Text::tr("无法移至回收站，游戏文件已保留。"));
    }
    const bool cleaned = clearInstallationData(*game, region, cache, index);
    installation_.installed(target);
    preloadStates_.remove(target);
    currentVersion_ = {};
    gamePage_->setPreload({}, false, false);
    gamePage_->setLaunchState(GameProcess::State::Idle, {});
    gamePage_->setVerifyStatus(Text::tr("尚未校验"), false);
    gamePage_->setVersionStatus(Text::tr("尚未查询"), true);
    gamePage_->setDownloadProgress({});
    gamePage_->setLanguage({});
    updateExecutableStatus();
    refreshLibrary();
    auto message = Text::tr("已卸载 %1，安装目录已移至回收站。").arg(name);
    if (!cleaned) message += " " + Text::tr("部分预下载缓存或文件索引未能清除。");
    setTaskStatus(message, !cleaned);
    appendTaskLog(message + " " + dir);
    saveSettings();
}

void MainWindow::manageVoices() {
    const auto* game = findGame(currentGameId_);
    const auto region = gamePage_->region();
    const auto dir = QDir(gamePage_->installDir()).canonicalPath();
    if (!game || taskKind_ != TaskKind::None || currentGameActive() || overlapsRunningGame(gamePage_->installDir())) return;
    if (gamePage_->installDir().isEmpty() || dir.isEmpty() || !QFileInfo(dir + "/" + game->executableFor(region)).isFile()) {
        gamePage_->setDownloadProgress(Text::tr("请先安装或导入游戏，再管理语音包"));
        return;
    }
    const auto packs = detectVoicePacks(*game, region, dir);
    QDialog dialog(this);
    dialog.setWindowTitle(game->displayName + " · " + regionDisplayName(region) + Text::tr(" · 语音包"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(16);
    auto* installed = new QGroupBox(Text::tr("已安装"), &dialog);
    auto* choices = new QButtonGroup(&dialog);
    auto* rows = new QGridLayout(installed);
    rows->setHorizontalSpacing(12);
    rows->setColumnStretch(1, 1);
    layout->addWidget(installed);
    QStringList missing = game->voices;
    if (packs.isEmpty()) rows->addWidget(new QLabel(Text::tr("尚未检测到本地语音包")), 0, 0);
    int installedRow = 0;
    for (const auto& pack : packs) {
        missing.removeAll(pack.id);
        const int row = installedRow++;
        const bool selected = gamePage_->language() == pack.id;
        auto* name = new QLabel(pack.name);
        name->setToolTip(pack.directory);
        rows->addWidget(name, row, 0);
        auto* size = new QLabel(QLocale().formattedDataSize(pack.bytes));
        size->setObjectName("muted");
        rows->addWidget(size, row, 1);
        auto* choose = new QPushButton(selected ? Text::tr("当前首选") : Text::tr("设为首选"));
        choose->setCheckable(true);
        choose->setChecked(selected);
        choose->setEnabled(!selected);
        choices->addButton(choose);
        choose->setObjectName("prefer-" + pack.id);
        rows->addWidget(choose, row, 2);
        connect(choose, &QPushButton::clicked, &dialog, [&, id = pack.id] {
            gamePage_->setLanguage(id);
            for (auto* button : choices->buttons()) {
                button->setEnabled(!button->isChecked());
                button->setText(button->isChecked() ? Text::tr("当前首选") : Text::tr("设为首选"));
            }
            updateExecutableStatus();
        });
        auto* repair = new QPushButton(Text::tr("修复"));
        rows->addWidget(repair, row, 3);
        connect(repair, &QPushButton::clicked, &dialog, [&, id = pack.id] {
            dialog.accept();
            startGameDownload(id);
        });
        auto* remove = new QPushButton(Text::tr("删除…"));
        remove->setObjectName("remove-" + pack.id);
        rows->addWidget(remove, row, 4);
        connect(remove, &QPushButton::clicked, &dialog, [&, pack] {
            QString text = Text::tr("%1 · %2\n永久删除%3语音包？共 %4 个文件，%5。\n%6")
                .arg(game->displayName, regionDisplayName(region), pack.name).arg(pack.files.size())
                .arg(QLocale().formattedDataSize(pack.bytes), dir);
            if (gamePage_->language() == pack.id) text += Text::tr("\n将同时清除该区服的启动器首选语音。");
            QMessageBox box(QMessageBox::Warning, Text::tr("删除语音包"), text, QMessageBox::Cancel, &dialog);
            box.setTextFormat(Qt::PlainText);
            box.setDetailedText(pack.files.join('\n'));
            auto* confirm = box.addButton(Text::tr("确认删除"), QMessageBox::DestructiveRole);
            box.setDefaultButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == confirm) {
                dialog.accept();
                removeVoice(pack);
            }
        });
    }
    if (!missing.isEmpty()) {
        auto* available = new QGroupBox(Text::tr("可安装"), &dialog);
        auto* list = new QGridLayout(available);
        list->setColumnStretch(0, 1);
        layout->addWidget(available);
        int row = 0;
        for (const auto& id : missing) {
            list->addWidget(new QLabel(voiceName(id)), row, 0);
            auto* install = new QPushButton(Text::tr("安装"));
            list->addWidget(install, row++, 1);
            connect(install, &QPushButton::clicked, &dialog, [&, id] {
                dialog.accept();
                startGameDownload(id);
            });
        }
    }
    auto* hint = new QLabel(Text::tr("首选语音仅保存在启动器中。实际配音请在游戏内切换。\n安装或修复前会联网获取清单，确认后才下载资源。"));
    hint->setObjectName("muted");
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* close = new QPushButton(Text::tr("关闭"));
    close->setDefault(true);
    layout->addWidget(close, 0, Qt::AlignRight);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.setMinimumWidth(560);
    dialog.exec();
}

void MainWindow::removeVoice(const VoicePack& pack) {
    if (taskKind_ != TaskKind::None || currentGameActive()) return;
    const auto gameId = currentGameId_;
    const auto region = gamePage_->region();
    const auto dir = QDir(gamePage_->installDir()).canonicalPath();
    taskKind_ = TaskKind::VoiceDelete;
    taskPanel_->begin(Text::tr("删除") + pack.name + Text::tr("语音包"), false);
    setTaskStatus(Text::tr("正在核对并删除语音文件…"));
    appendTaskLog(dir + " · " + QLocale().formattedDataSize(pack.bytes));
    auto* thread = new QThread(this);
    cancelAutoCheck();
    removal_ = new VoiceRemoval(gameId, region, dir, pack);
    removal_->moveToThread(thread);
    connect(thread, &QThread::started, removal_, &VoiceRemoval::run);
    connect(removal_, &VoiceRemoval::progress, this, &MainWindow::setTaskProgress);
    connect(removal_, &VoiceRemoval::finished, this, [this, thread, gameId, region, id = pack.id, target = currentTarget_](bool ok, const QString& message) {
        setTaskStatus(message, !ok && !cancelRequested_);
        appendTaskLog(message);
        auto& config = settings_.game(gameId).regions[regionId(region)];
        if (ok && config.language == id) {
            config.language.clear();
            if (currentGameId_ == gameId) gamePage_->setLanguage({});
            saveSettings();
        }
        if (ok) preloadStates_.remove(target);
        if (currentTarget_ == target) {
            if (ok) {
                currentVersion_.preloaded = false;
                const QDir cache(patchCache(gameId, region, gamePage_->installDir()));
                gamePage_->setPreload(currentVersion_.upcoming, false, cache.exists() && !cache.isEmpty());
            }
            updateExecutableStatus();
            scheduleAutoCheck();
        }
        removal_ = nullptr;
        thread->quit();
    });
    startWorker(thread, removal_);
}

void MainWindow::startGameDownload(const QString& category, bool preload) {
    if (taskKind_ != TaskKind::None || (!preload && currentGameActive())) return;
    writeBackFromPage();
    if (currentGameId_.isEmpty()) return;
    const GameDescriptor* game = findGame(currentGameId_);
    const QString dir = gamePage_->installDir();
    const bool voice = category != "game";
    const auto previous = gamePage_->gameAction();
    const auto action = refreshGameAction();
    if (action == GameAction::InvalidPath || action != previous) return;
    if (preload && (action != GameAction::Ready || currentVersion_.upcoming.isEmpty())) return;
    if (!QFileInfo(dir).isDir()) {
        QString error;
        if (voice || paths::ensureDir(dir, &error).isEmpty()) {
            gamePage_->setDownloadProgress(voice ? Text::tr("请先安装游戏") : error);
            return;
        }
        if (refreshGameAction() == GameAction::InvalidPath) return;
    }
    cancelAutoCheck();
    const auto verb = preload ? Text::tr("预下载") : action == GameAction::Ready ? Text::tr("修复") : gamePage_->actionName();
    const QString operation = voice ? Text::tr("处理") + voiceName(category) + Text::tr("语音包") : verb + " · " + game->displayName;
    const QString target = QString("%1 · %2 · %3").arg(game->displayName, regionDisplayName(gamePage_->region()),
        voice ? voiceName(category) + Text::tr("语音包") : Text::tr("游戏本体"));
    const QString proxy = proxyModeDisplayName(settings_.gameProxy.mode);
    downloadTarget_ = currentTarget_;
    if (!voice && !preload) {
        downloadOperation_ = action == GameAction::Update ? Text::tr("更新中…") :
                             action == GameAction::Download ? Text::tr("下载中…") : Text::tr("修复中…");
        gamePage_->setOperationText(downloadOperation_);
    }
    preloading_ = preload;
    if (preload) preloadStates_.insert(downloadTarget_, currentVersion_);
    gamePage_->setPreloading(preload);
    taskKind_ = TaskKind::GameDownload;
    taskPanel_->begin(operation + " · " + regionDisplayName(gamePage_->region()), false);
    taskPanel_->setStatus(Text::tr("获取官方清单…"));
    gamePage_->setDownloadProgress(Text::tr("准备中…"));

    QThread* thread = new QThread(this);
    gameDownloader_ =
        new GameDownloader(game->id, gamePage_->region(), dir, settings_.gameProxy, 24, true, false, category);
    if (!voice && action == GameAction::Download)
        gameDownloader_->setInitialVoice(voiceForLanguage(activeLanguage_));
    const bool updating = !voice && !preload && action == GameAction::Update;
    if (preload || updating)
        gameDownloader_->setPatchSource(currentVersion_.local, preload ? currentVersion_.upcoming : QString());
    gameDownloader_->setRateLimit(taskPanel_->rateLimit());
    if (!suppressConfirm_ && !updating) gameDownloader_->requireConfirmation();
    else taskPanel_->showTransfer(true);
    connect(gameDownloader_, &GameDownloader::transferStats, taskPanel_, &TaskPanel::transferStats);
    connect(gameDownloader_, &GameDownloader::patching, this, [this](int done, int total, qint64 bytes) {
        const auto message = Text::tr("合成差分文件 %1/%2 · 已下载 %3")
            .arg(done).arg(total).arg(QLocale().formattedDataSize(bytes, 2));
        setTaskStatus(message);
        if (total) setTaskProgress(int(100LL * done / total));
        if (currentTarget_ == downloadTarget_) gamePage_->setDownloadProgress(message);
    });
    connect(gameDownloader_, &GameDownloader::publishing, this, [this](int done, int total) {
        taskPanel_->showTransfer(false);
        const QString text = Text::tr("替换并复核文件 %1/%2").arg(done).arg(total);
        setTaskStatus(text);
        if (total) setTaskProgress(static_cast<int>(100LL * done / total));
        if (currentTarget_ == downloadTarget_) gamePage_->setDownloadProgress(text);
    });
    gameDownloader_->moveToThread(thread);
    connect(gameDownloader_, &GameDownloader::planning, this, [this](int checked, int total) {
        const QString text = Text::tr("核对可复用分块 · 文件 %1/%2").arg(checked).arg(total);
        setTaskStatus(text);
        if (currentTarget_ == downloadTarget_) gamePage_->setDownloadProgress(text);
        if (total) setTaskProgress(static_cast<int>(100LL * checked / total));
    });
    const auto destination = preload ? patchCache(game->id, gamePage_->region(), dir) : dir;
    connect(gameDownloader_, &GameDownloader::planReady, this,
            [this, target, proxy, destination, operation, preload](const DownloadReport& plan) {
        if (closing_ || cancelRequested_ || !gameDownloader_) return;
        setTaskStatus(Text::tr("等待确认计划"));
        const QLocale locale;
        const auto count = (preload ? Text::tr("待下载补丁包") : Text::tr("待处理文件"))
            + " · " + QString::number(plan.filesNeeded);
        QString text = (Text::tr("%1 · %2\n%3\n代理：%4\n\n%5\n预计下载：%6（%7 字节）") +
                                     Text::tr("\n预计峰值新增空间：%8\n当前可用空间：%9\n\n继续执行吗？"))
            .arg(target, plan.version, destination, proxy, count,
                 locale.formattedDataSize(plan.bytesPlanned, 2), locale.toString(plan.bytesPlanned),
                 locale.formattedDataSize(plan.spaceNeeded, 2),
                 plan.spaceAvailable < 0 ? Text::tr("未知") : locale.formattedDataSize(plan.spaceAvailable, 2));
        if (preload) {
            text.prepend(Text::tr("只缓存补丁，正式发布后再更新。预下载期间可以继续游戏。\n"));
        }
        for (const auto& note : plan.patchNotes) text.prepend(note + "\n");
        if (!plan.voices.isEmpty()) text.prepend(Text::tr("同步语音：") + plan.voices.join("、") + "\n");
        if (!plan.obsolete.isEmpty())
            text.prepend(Text::tr("将清理 %1 个未改动的废弃文件，详见明细。\n").arg(plan.obsolete.size()));
        auto* box = new QMessageBox(QMessageBox::Question, Text::tr("确认") + operation, text,
                                    QMessageBox::Yes | QMessageBox::Cancel, this);
        if (!plan.obsolete.isEmpty()) box->setDetailedText(plan.obsolete.join('\n'));
        box->setTextFormat(Qt::PlainText);
        box->setDefaultButton(QMessageBox::Cancel);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QMessageBox::finished, this, [this, operation](int answer) {
            if (!gameDownloader_ || cancelRequested_ || closing_) return;
            if (answer == QMessageBox::Yes) {
                taskPanel_->begin(operation, false);
                setTaskStatus(Text::tr("正在处理分块…"));
                setTaskProgress(0);
                taskPanel_->showTransfer(true);
                gameDownloader_->confirmPlan();
            } else cancelCurrentTask();
        });
        connect(gameDownloader_, &GameDownloader::finished, box, &QWidget::close);
        box->open();
    });
    connect(thread, &QThread::started, gameDownloader_, &GameDownloader::run);
    connect(gameDownloader_, &GameDownloader::log, this, [this](const QString& line) { appendTaskLog(line); });
    connect(gameDownloader_, &GameDownloader::scanning, this, [this](int checked, int total) {
        const auto message = Text::tr("扫描本地文件 %1/%2").arg(checked).arg(total);
        setTaskStatus(message);
        if (currentTarget_ == downloadTarget_) gamePage_->setDownloadProgress(message);
        if (total) setTaskProgress(static_cast<int>(100LL * checked / total));
    });
    connect(gameDownloader_, &GameDownloader::progress, this,
            [this, preload](qint64 done, qint64 total, int filesDone, int filesTotal, qint64 received) {
                if (total > 0) setTaskProgress(static_cast<int>(done * 100.0 / total));
                const auto text = Text::tr("%1 %2/%3 · 已下载 %4")
                    .arg(preload ? Text::tr("缓存补丁包") : Text::tr("处理文件")).arg(filesDone).arg(filesTotal)
                    .arg(QLocale().formattedDataSize(received, 2));
                setTaskStatus(text);
                if (currentTarget_ == downloadTarget_) gamePage_->setDownloadProgress(text);
                smokeDownloadProgress_ = true;
            });
    connect(gameDownloader_, &GameDownloader::finished, this,
            [this, thread, voice, preload, id = game->id, region = gamePage_->region(),
             cache = patchCache(game->id, gamePage_->region(), dir)](const DownloadReport& report) {
                for (const auto& note : report.notes) appendTaskLog(note);
                if (report.ok) {
                    const QString text = preload ? Text::tr("已预下载 %1，等待正式发布").arg(report.version) : Text::tr("完成：处理 %1 个文件").arg(report.filesDone);
                    setTaskStatus(text);
                    if (preload) {
                        preloadStates_[downloadTarget_].preloaded = true;
                        if (currentTarget_ == downloadTarget_) currentVersion_.preloaded = true;
                    } else {
                        preloadStates_.remove(downloadTarget_);
                        if (!voice) installation_.installed(downloadTarget_);
                    }
                    if (!report.initialVoice.isEmpty()) {
                        auto& config = settings_.game(id).regions[regionId(region)];
                        if (InstallationState::key(id, region, config.installDir) == downloadTarget_) {
                            config.language = report.initialVoice;
                            if (currentTarget_ == downloadTarget_) gamePage_->setLanguage(report.initialVoice);
                            saveSettings();
                        }
                    }
                    if (currentTarget_ == downloadTarget_) {
                        gamePage_->setDownloadProgress(text);
                        if (preload) gamePage_->setPreload(report.version, true, true);
                        if (voice) {
                            currentVersion_.preloaded = false;
                            gamePage_->setPreload(currentVersion_.upcoming, false, QDir(cache).exists() && !QDir(cache).isEmpty());
                        }
                        if (!voice && !preload) {
                            currentVersion_ = {};
                            currentVersion_.ok = true;
                            currentVersion_.local = currentVersion_.latest = report.version;
                            gamePage_->setPreload({}, false, QDir(cache).exists() && !QDir(cache).isEmpty());
                            gamePage_->setVerifyStatus(Text::tr("文件已核对"), true);
                            gamePage_->setVersionStatus(Text::tr("本地 ") + report.version, true);
                        }
                    }
                    appendTaskLog(text);
                } else {
                    const QString text = report.canceled ? (preload ? Text::tr("已取消预下载，保留已有缓存") : Text::tr("已取消"))
                                                         : (Text::tr("失败：") + report.error);
                    setTaskStatus(text, !report.canceled);
                    if (currentTarget_ == downloadTarget_) gamePage_->setDownloadProgress(text);
                    appendTaskLog(text);
                    for (const auto& failure : report.failures) appendTaskLog(failure);
                }
                if (currentTarget_ == downloadTarget_) {
                    updateExecutableStatus();
                    scheduleAutoCheck();
                }
                if (!voice && stack_->currentIndex() == 0) refreshLibrary();
                gameDownloader_ = nullptr;
                thread->quit();
            });
    startWorker(thread, gameDownloader_);
}

void MainWindow::startLaunch() {
    auto* process = currentProcess();
    if (closing_ || preparingPrefix_ || !process || process->isActive() || !canLaunchDuringTask()) return;
    writeBackFromPage();
    if (refreshGameAction() != GameAction::Ready) return;
    const GameDescriptor* game = findGame(currentGameId_);
    const Region region = gamePage_->region();

    const auto* display = screen();
    const QSize pixels = display ? display->size() * display->devicePixelRatio() : QSize{};
    const PlanResult result = buildLaunchPlan(settings_, *game, region, pixels);
    if (!result.ok) {
        QString action = Text::tr("请检查安装路径、前缀与组件设置后重试。");
        if (result.errorStage == Text::tr("组件")) {
            action = Text::tr("请到「启动器设置」选择或安装 UMU 与 DW-Proton，确认路径指向可执行文件或版本目录。");
        } else if (result.errorStage == Text::tr("安装")) {
            action = Text::tr("请确认区服与安装目录匹配，或先在游戏内完成下载与更新。");
        } else if (result.errorStage == Text::tr("网络")) {
            action = Text::tr("请在「启动器设置」检查组件下载代理的模式与地址。");
        }
        QMessageBox::warning(this, Text::tr("无法启动"),
                             Text::tr("阶段：%1\n原因：%2\n\n%3")
                                 .arg(result.errorStage, result.errorMessage, action));
        gamePage_->setLaunchState(GameProcess::State::Failed, result.errorMessage);
        return;
    }

    const auto legacy = settings_.regionConfig(*game, region).legacyPrefix;
    if (!legacy.isEmpty()) {
        // 旧前缀可能有数 GB。在后台复制，完成后重新检查启动条件。
        preparingPrefix_ = true;
        auto* progress = new QProgressDialog(Text::tr("正在迁移 Wine 前缀…"), QString(), 0, 0, this);
        progress->setCancelButton(nullptr);
        progress->setWindowModality(Qt::WindowModal);
        progress->setWindowFlag(Qt::WindowCloseButtonHint, false);
        progress->show();
        auto error = std::make_shared<QString>();
        auto* worker = QThread::create([game, region, legacy, error] {
            *error = prepareWinePrefix(*game, region, legacy);
        });
        connect(worker, &QThread::finished, this, [this, worker, game, region, progress, error] {
            worker->deleteLater();
            preparingPrefix_ = false;
            progress->hide();
            progress->deleteLater();
            if (!error->isEmpty()) {
                QMessageBox::warning(this, Text::tr("无法启动"), *error);
                return;
            }
            settings_.game(game->id).regions[regionId(region)].legacyPrefix.clear();
            if (currentGameId_ == game->id) gamePage_->clearLegacyPrefix(region);
            saveSettings();
            if (currentGameId_ == game->id && gamePage_->region() == region) startLaunch();
        });
        worker->start();
        return;
    }
    const auto prefixError = prepareWinePrefix(*game, region, {});
    if (!prefixError.isEmpty()) {
        QMessageBox::warning(this, Text::tr("无法启动"), prefixError);
        return;
    }

    const auto stem = paths::logDir() + "/" + game->id + "_" + regionId(region) + "_" +
                      QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    QString logFile = stem + ".log";
    for (int i = 1; QFileInfo::exists(logFile); ++i) logFile = stem + "-" + QString::number(i) + ".log";

    QString error;
    if (!process->start(result.plan, logFile, &error)) {
        gamePage_->setLaunchState(GameProcess::State::Failed, error);
        QMessageBox::warning(this, Text::tr("无法启动"), error);
        return;
    }
    gamePage_->setLaunchState(GameProcess::State::Starting, Text::tr("启动中…"));
}

void MainWindow::stopLaunch() {
    if (!currentGameActive()) return;
    currentProcess()->stop();
    gamePage_->setLaunchState(GameProcess::State::Stopping, Text::tr("停止中…"));
}

void MainWindow::refreshLaunchLog() {
    const QDir dir(paths::logDir());
    const QString prefix = currentGameId_.isEmpty() ? QString() :
        currentGameId_ + "_" + regionId(gamePage_->region()) + "_";
    QString path;
    if (currentProcess() && QFileInfo(currentProcess()->logPath()).isFile() &&
        QFileInfo(currentProcess()->logPath()).fileName().startsWith(prefix)) {
        path = currentProcess()->logPath();
    } else {
        QStringList filters;
        if (prefix.isEmpty()) {
            for (const auto& game : games()) filters << game.id + "_*.log";
        } else {
            filters << prefix + "*.log";
        }
        const auto files = dir.entryList(filters, QDir::Files | QDir::NoSymLinks, QDir::Time);
        if (!files.isEmpty()) path = dir.filePath(files.first());
    }
    if (path == logFilePath_ && !path.isEmpty()) return;
    logFilePath_ = path;
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        logPanel_->setLaunchLog({});
        return;
    }
    // 限制历史读取量，避免大体积 Proton 日志阻塞界面。
    constexpr qint64 tail = 1024 * 1024;
    if (file.size() > tail && file.seek(file.size() - tail)) file.readLine(tail);
    QByteArray text = file.read(tail);
    if (text.endsWith('\n')) text.chop(1);
    logPanel_->setLaunchLog(QString::fromUtf8(text));
}

void MainWindow::browseInstallDir(bool importMode) {
    if (currentGameId_.isEmpty()) return;
    const GameDescriptor* game = findGame(currentGameId_);
    const QString dir = QFileDialog::getExistingDirectory(
        this, importMode ? Text::tr("选择已有的游戏安装目录") : Text::tr("选择游戏安装目录"), gamePage_->installDir());
    if (dir.isEmpty()) return;
    gamePage_->setInstallDir(dir);
    if (importMode) {
        const Region region = gamePage_->region();
        const QFileInfo executable(dir + "/" + game->executableFor(region));
        if (!executable.isFile()) {
            QMessageBox::warning(
                this, Text::tr("导入的目录可能不匹配"),
                Text::tr("目录：%1\n缺少 %2（%3）。\n\n已保留该路径，请确认区服或安装是否完整。")
                    .arg(dir, game->executableFor(region), regionDisplayName(region)));
        }
    }
    writeBackFromPage();
}

void MainWindow::browseLibraryRoot() {
    const QString dir = QFileDialog::getExistingDirectory(this, Text::tr("选择游戏库目录"), settings_.libraryRoot);
    if (dir.isEmpty()) return;
    settingsPage_->setLibraryRoot(paths::normalizeLibraryRoot(dir));
}

void MainWindow::changeComponent(const ComponentChange& change) {
    if (taskKind_ != TaskKind::None || anyGameActive() || settings_.recoveryRequired) {
        setTaskStatus(settings_.recoveryRequired ? Text::tr("请在游戏库设置中保存以恢复配置") :
                      Text::tr("请先停止游戏并等待当前任务完成"), true);
        return;
    }
    auto candidate = settings_;
    auto& config = componentConfig(candidate, change.kind);
    QString error;
    switch (change.type) {
        case ComponentChange::Select:
            if (!selectComponent(config, change.id) || !componentAvailable(change.kind, config.path))
                error = Text::tr("该版本已不可用，请重新定位");
            break;
        case ComponentChange::External:
            addExternal(config, change.kind, change.path, change.id, error);
            break;
        case ComponentChange::Root:
            if (!change.path.isEmpty() && (!QDir::isAbsolutePath(change.path) || !QFileInfo(change.path).isDir()))
                error = Text::tr("请选择有效的安装目录");
            else config.installRoot = change.path;
            break;
        case ComponentChange::Remove:
        case ComponentChange::Trash:
            removeComponent(candidate, change.kind, change.id, change.type == ComponentChange::Trash, error);
            break;
    }
    if (!error.isEmpty() || !candidate.save(&error)) {
        setTaskStatus(error, true);
        settingsPage_->setSettings(settings_);
        return;
    }
    settings_ = candidate;
    settingsPage_->setSettings(settings_);
    if (!currentGameId_.isEmpty()) gamePage_->refreshFromSettings(settings_);
    setTaskStatus(componentKindDisplayName(change.kind) + Text::tr(" 设置已更新"));
}

void MainWindow::saveSettingsPage() {
    Settings candidate = settings_;
    settingsPage_->applyTo(candidate);
    migrateComponents(candidate);
    if (candidate.componentProxy.mode == ProxyMode::Custom && candidate.componentProxy.url.trimmed().isEmpty()) {
        taskPanel_->setStatus(Text::tr("组件下载代理选择了自定义，但没有填写地址"), true);
        return;
    }
    if (candidate.gameProxy.mode == ProxyMode::Custom && candidate.gameProxy.url.trimmed().isEmpty()) {
        taskPanel_->setStatus(Text::tr("游戏下载代理选择了自定义，但没有填写地址"), true);
        return;
    }

    QString error;
    const auto selectedRoot = candidate.libraryRoot;
    candidate.libraryRoot = settings_.libraryRoot;
    if (!prepareLibrary(selectedRoot, candidate, &error)) {
        taskPanel_->setStatus(error, true);
        return;
    }
    QString saveError;
    if (candidate.recoveryRequired) {
        const QString file = paths::configFile();
        const QString backup = file + ".bak-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (QFileInfo::exists(file)) {
            if (!QFile::copy(file, backup)) {
                setTaskStatus(Text::tr("原配置备份失败，未覆盖：") + file, true);
                return;
            }
            appendTaskLog(Text::tr("已备份原配置：") + backup);
        }
        candidate.recoveryRequired = false;
    }
    if (!candidate.save(&saveError)) {
        taskPanel_->setStatus(saveError, true);
        return;
    }
    // 只有成功后才替换内存配置，失败时保持原值。
    settings_ = candidate;
    settingsPage_->markClean();
    refreshLibrary();
    if (!currentGameId_.isEmpty()) gamePage_->refreshFromSettings(settings_);
    settingsPage_->setSettings(settings_);
    taskPanel_->setStatus(Text::tr("设置已保存"));
}

void MainWindow::installFromUrl(ComponentKind kind, const QString& url, const QString& sha256,
                                const QString& version) {
    if (url.isEmpty()) {
        taskPanel_->setStatus(Text::tr("请填写下载地址"), true);
        return;
    }
    beginDownload(kind, url, sha256, version);
}

void MainWindow::installFromFile(ComponentKind kind, const QString& path, const QString& sha256,
                                 const QString& version) {
    if (taskKind_ != TaskKind::None) {
        taskPanel_->setStatus(Text::tr("已有任务在进行，完成后再安装组件"), true);
        return;
    }
    if (path.isEmpty()) return;
    beginInstall(kind, path, sha256, version);
}

void MainWindow::beginDownload(ComponentKind kind, const QString& url, const QString& sha256,
                               const QString& version) {
    if (taskKind_ != TaskKind::None) return;
    if (anyGameActive()) {
        setTaskStatus(Text::tr("请先停止游戏，再安装组件"), true);
        return;
    }
    if (settings_.recoveryRequired) {
        setTaskStatus(Text::tr("请先保存设置以恢复配置"), true);
        return;
    }
    taskKind_ = TaskKind::Download;
    taskPanel_->begin(Text::tr("下载 ") + componentKindDisplayName(kind), false);
    taskPanel_->setStatus(Text::tr("下载中…"));

    const QString fileName = QUrl(url).fileName().isEmpty() ? "component.tar.gz" : QUrl(url).fileName();
    const QString dest = paths::downloadsDir() + "/" + fileName;

    QThread* thread = new QThread(this);
    downloader_ = new Downloader(url, dest, settings_.componentProxy, sha256);
    downloader_->moveToThread(thread);
    connect(thread, &QThread::started, downloader_, &Downloader::run);
    connect(downloader_, &Downloader::progress, this, [this](qint64 received, qint64 total) {
        if (total > 0) {
            setTaskProgress(static_cast<int>(received * 100 / total));
            setTaskStatus(Text::tr("下载中 %1/%2 MiB").arg(received / (1024 * 1024)).arg(total / (1024 * 1024)));
        } else {
            setTaskStatus(Text::tr("下载中 %1 MiB").arg(received / (1024 * 1024)));
        }
    });
    connect(downloader_, &Downloader::finished, this,
            [this, kind, sha256, version, thread](const DownloadResult& result) {
                downloader_ = nullptr;
                thread->quit();
                if (!result.ok) {
                    setTaskStatus(result.error, true);
                    return;
                }
                appendTaskLog(Text::tr("下载完成：%1（%2 MiB）").arg(result.path).arg(result.bytes / (1024 * 1024)));
                nextTask_ = [this, kind, path = result.path, sha256, version] {
                    beginInstall(kind, path, sha256, version);
                };
            });
    startWorker(thread, downloader_);
}

void MainWindow::beginInstall(ComponentKind kind, const QString& archive, const QString& sha256,
                              const QString& version) {
    if (taskKind_ != TaskKind::None) return;
    if (anyGameActive()) {
        setTaskStatus(Text::tr("请先停止游戏，再安装组件"), true);
        return;
    }
    if (settings_.recoveryRequired) {
        setTaskStatus(Text::tr("请先保存设置以恢复配置"), true);
        return;
    }
    taskKind_ = TaskKind::Install;
    taskPanel_->begin(Text::tr("安装 ") + componentKindDisplayName(kind), false);
    taskPanel_->setStatus(Text::tr("安装中…"));

    QThread* thread = new QThread(this);
    installer_ = new ComponentInstaller(kind, archive, sha256, version,
        kind == ComponentKind::Umu ? settings_.umu.installRoot : settings_.proton.installRoot);
    installer_->moveToThread(thread);
    connect(thread, &QThread::started, installer_, &ComponentInstaller::run);
    connect(installer_, &ComponentInstaller::progress, this, [this](const QString& stage, int percent) {
        setTaskProgress(percent);
        setTaskStatus(stage);
    });
    connect(installer_, &ComponentInstaller::finished, this,
            [this, kind, thread](const InstallResult& result) {
                finishInstall(kind, result);
                installer_ = nullptr;
                thread->quit();
            });
    startWorker(thread, installer_);
}

void MainWindow::finishInstall(ComponentKind kind, const InstallResult& result) {
    if (!result.ok) {
        setTaskStatus(result.error, true);
        return;
    }
    auto& config = componentConfig(settings_, kind);
    const auto id = registerInstall(config, kind, result);
    settingsPage_->setSettings(settings_);
    if (!currentGameId_.isEmpty()) gamePage_->refreshFromSettings(settings_);
    QString error;
    if (!settings_.save(&error)) {
        setTaskStatus(Text::tr("组件已安装，配置未保存：") + error, true);
        return;
    }
    setTaskStatus(Text::tr("%1 %2 安装完成").arg(componentKindDisplayName(kind), result.version));
    appendTaskLog(Text::tr("安装到 ") + result.installedPath);
    if (config.currentId != id) {
        nextTask_ = [this, kind, id, version = result.version] {
            const auto text = componentKindDisplayName(kind) + " " + version + Text::tr(" 已安装。设为全局默认版本吗？");
            if (QMessageBox::question(this, Text::tr("切换版本"), text, QMessageBox::Yes | QMessageBox::No,
                                      QMessageBox::No) == QMessageBox::Yes)
                changeComponent({kind, ComponentChange::Select, id, {}});
        };
    }
}

void MainWindow::setTaskProgress(int percent) { taskPanel_->setProgress(percent); }

void MainWindow::setTaskStatus(const QString& text, bool error) { taskPanel_->setStatus(text, error); }

void MainWindow::appendTaskLog(const QString& line) { taskPanel_->appendLog(line); }

// 结果回调只请求退出。线程真正结束后才能释放任务槽或启动下一阶段。
void MainWindow::startWorker(QThread* thread, QObject* worker) {
    if (taskKind_ == TaskKind::Install || taskKind_ == TaskKind::Download) settingsPage_->setEditingEnabled(false);
    if (taskKind_ != TaskKind::Install && taskKind_ != TaskKind::Download)
        taskDirectory_ = QDir(gamePage_->installDir()).canonicalPath();
    updateTaskControls();
    workerThread_ = thread;
    cancelRequested_ = false;
    connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread] {
        workerThread_ = nullptr;
        thread->deleteLater();
        endTask();
        auto next = std::exchange(nextTask_, nullptr);
        if (closing_) QTimer::singleShot(0, this, &QWidget::close);
        else if (next && !cancelRequested_) next();
        else if (next) setTaskStatus(Text::tr("已取消"));
    });
    thread->start();
}

void MainWindow::endTask() {
    settingsPage_->setEditingEnabled(true);
    taskKind_ = TaskKind::None;
    taskDirectory_.clear();
    preloading_ = false;
    downloadOperation_.clear();
    gamePage_->setOperationText({});
    gamePage_->setPreloading(false);
    taskPanel_->finish();
    gamePage_->setBusy(false);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (preparingPrefix_) {
        event->ignore();
        return;
    }
    if (!closing_ && settingsPage_->hasUnsavedEdits()) {
        const auto choice = QMessageBox::question(this, Text::tr("退出栈跃"), Text::tr("是否保存设置页的修改？"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (choice == QMessageBox::Save) saveSettingsPage();
        if (choice == QMessageBox::Cancel ||
            (choice == QMessageBox::Save && settingsPage_->hasUnsavedEdits())) {
            event->ignore();
            return;
        }
    }
    if (!closing_ && anyGameActive() &&
        QMessageBox::question(this, Text::tr("退出栈跃"), Text::tr("退出将停止所有正在运行的游戏。仍要退出吗？")) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    cancelAutoCheck();
    if (workerThread_ || autoThread_ || anyGameActive()) {
        event->ignore();
        if (!closing_) {
            closing_ = true;
            setEnabled(false);
            if (workerThread_) cancelCurrentTask();
            for (auto* process : processes_) if (process->isActive()) process->stop();
        }
        return;
    }
    writeBackFromPage();
    saveSettings();
    event->accept();
}


void MainWindow::grabSmoke(const QString& name) {
    if (smokeDir_.isEmpty()) return;
    const QString path = smokeDir_ + "/" + name + ".png";
    grab().save(path);
    appendTaskLog(Text::tr("[冒烟] 截图 ") + path);
}

void MainWindow::advanceSmoke() {
    if (smokeIndex_ >= smokeSteps_.size()) {
        smokeTimer_->stop();
        close();
        return;
    }
    if (++smokeTicks_ > 400) {
        appendTaskLog(Text::tr("[冒烟] 步骤超时，结束"));
        smokeTimer_->stop();
        close();
        return;
    }
    if (smokeSteps_[smokeIndex_]()) {
        ++smokeIndex_;
        smokeTicks_ = 0;
    }
}

void MainWindow::runUiSmoke(const QString& outputDir, bool withLaunch) {
    smokeDir_ = outputDir;
    QDir().mkpath(outputDir);
    resize(1400, 900);
    show();

    const bool skipVerify = qEnvironmentVariableIsSet("QUAYBOLT_SMOKE_SKIP_VERIFY");
    smokeSteps_.clear();
    smokeSteps_.push_back([this] {
        grabSmoke("01-library");
        return true;
    });
    smokeSteps_.push_back([this] {
        openGame("hsr");
        return true;
    });
    smokeSteps_.push_back([this] {
        gamePage_->setRegion(Region::Global);
        updateExecutableStatus();
        return true;
    });
    if (!skipVerify) {
        smokeSteps_.push_back([this] {
            grabSmoke("02-game-global");
            startVerify();
            return true;
        });
        smokeSteps_.push_back([this] {
            if (taskKind_ != TaskKind::Verify) return false;
            cancelCurrentTask();
            return true;
        });
        smokeSteps_.push_back([this] {
            if (taskKind_ == TaskKind::Verify) return false;
            grabSmoke("03-verify-canceled");
            startVerify();
            return true;
        });
        smokeSteps_.push_back([this] {
            if (taskKind_ == TaskKind::Verify) return false;
            grabSmoke("04-verify");
            return true;
        });
    }
    smokeSteps_.push_back([this] {
        gamePage_->setRegion(Region::China);
        grabSmoke("05-game-china");
        gamePage_->showConfiguration(true);
        gamePage_->expandAdvanced();
        return true;
    });
    if (qEnvironmentVariableIsSet("QUAYBOLT_SMOKE_DOWNLOAD")) {
        suppressConfirm_ = true;
        smokeSteps_.push_back([this] {
            // 下载步骤固定用国际服（测试配置指向一个不完整的小目录）。
            gamePage_->setRegion(Region::Global);
            updateExecutableStatus();
            startGameDownload("game");
            return true;
        });
        smokeSteps_.push_back([this] {
            if (taskKind_ != TaskKind::GameDownload || !smokeDownloadProgress_) return false;
            grabSmoke("10-download");
            cancelCurrentTask();
            return true;
        });
        smokeSteps_.push_back([this] {
            if (taskKind_ == TaskKind::GameDownload) return false;
            grabSmoke("11-download-canceled");
            return true;
        });
    }
    smokeSteps_.push_back([this] {
        startVersionCheck();
        return true;
    });
    smokeSteps_.push_back([this] {
        if (taskKind_ == TaskKind::Version) return false;
        grabSmoke("06-version");
        return true;
    });
    smokeSteps_.push_back([this] {
        showSettings();
        return true;
    });
    smokeSteps_.push_back([this] {
        grabSmoke("07-settings");
        showLibrary();
        return true;
    });
    if (withLaunch) {
        smokeSteps_.push_back([this] {
            openGame("hsr");
            startLaunch();
            return true;
        });
        smokeSteps_.push_back([this] {
            if (currentProcess()->state() != GameProcess::State::Running) return false;
            grabSmoke("08-running");
            return true;
        });
        smokeSteps_.push_back([this] {
            stopLaunch();
            return true;
        });
        smokeSteps_.push_back([this] {
            if (anyGameActive()) return false;
            grabSmoke("09-stopped");
            return true;
        });
    }
    smokeSteps_.push_back([this] {
        close();
        return true;
    });

    smokeTimer_ = new QTimer(this);
    smokeTimer_->setInterval(700);
    connect(smokeTimer_, &QTimer::timeout, this, &MainWindow::advanceSmoke);
    smokeTimer_->start();
}

}  // namespace quaybolt
