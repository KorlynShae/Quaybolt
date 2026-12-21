#include "Language.h"
#include "GamePage.h"
#include "ComponentRegistry.h"
#include "Paths.h"
#include "Theme.h"
#include <QFrame>
#include <QShortcut>

#include <QCheckBox>
#include <QPainter>
#include <QResizeEvent>
#include <QStandardPaths>
#include <QVariantAnimation>
#include <algorithm>
#include <QComboBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace quaybolt {
namespace {

// 标签与开关使用同一个点击区域，保留键盘操作和无障碍状态。
class CursorSwitch final : public QCheckBox {
public:
    explicit CursorSwitch(QWidget* parent) : QCheckBox(parent) {
        setText(Text::tr("鼠标锁定"));
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(Text::tr("鼠标锁定"));
        slide_.setDuration(130);
        slide_.setEasingCurve(QEasingCurve::OutCubic);
        connect(&slide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            position_ = value.toReal();
            update();
        });
        connect(this, &QCheckBox::toggled, this, [this](bool checked) {
            slide_.stop();
            const qreal target = checked ? 1.0 : 0.0;
            if (!isVisible()) {
                position_ = target;
                return;
            }
            slide_.setStartValue(position_);
            slide_.setEndValue(target);
            slide_.start();
        });
    }

    QSize sizeHint() const override {
        return {fontMetrics().horizontalAdvance(text()) + 60, std::max(30, fontMetrics().height() + 6)};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    bool hitButton(const QPoint& point) const override { return rect().contains(point); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(palette().windowText().color());
        p.drawText(rect().adjusted(4, 0, -50, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
        if (!isEnabled()) p.setOpacity(0.55);
        const bool dark = palette().window().color().lightness() < 128;
        QColor track = isChecked() ? palette().highlight().color()
                                   : QColor(dark ? "#53627a" : "#8996ab");
        if (isEnabled() && underMouse()) track = track.lighter(110);
        if (hasFocus()) {
            p.setPen(QPen(palette().windowText().color(), 1.5));
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
        }
        p.translate(width() - 50, (height() - 30) / 2);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(QRectF(4, 4, 42, 22), 11, 11);
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(15 + 20 * position_, 15), 8, 8);
    }

private:
    QVariantAnimation slide_;
    qreal position_ = 0;
};

}  // namespace

GamePage::GamePage(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSizeConstraint(QLayout::SetMinimumSize);
    launcher_ = new QWidget(this);
    root->addWidget(launcher_);
    auto* launch = new QVBoxLayout(launcher_);
    launch->setContentsMargins(24, 20, 32, 46);
    launch->setSpacing(10);
    auto* back = new QPushButton(Text::tr("←  返回"), launcher_);
    back->setObjectName("backToLibrary");
    back->setCursor(Qt::PointingHandCursor);
    back->setToolTip(Text::tr("游戏库"));
    launch->addWidget(back, 0, Qt::AlignLeft);
    connect(back, &QPushButton::clicked, this, &GamePage::backRequested);
    launch->addStretch();

    auto* cursor = new QFrame(launcher_);
    cursor->setObjectName("cursorPlate");
    auto* cursorLayout = new QHBoxLayout(cursor);
    cursorLayout->setContentsMargins(10, 2, 10, 2);
    gamescopeBox_ = new CursorSwitch(cursor);
    gamescopeBox_->setObjectName("lockCursor");
    cursorLayout->addWidget(gamescopeBox_);
    launch->addWidget(cursor, 0, Qt::AlignRight);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(12);
    controls->addStretch();
    configure_ = new QPushButton(Theme::icon("folder"), Text::tr("管理游戏"), launcher_);
    configure_->setObjectName("gameSettings");
    configure_->setIconSize(QSize(20, 20));
    configure_->setMinimumSize(132, 54);
    primaryButton_ = new QPushButton(launcher_);
    primaryButton_->setObjectName("primary");
    primaryButton_->setMinimumSize(206, 54);
    for (auto* button : {configure_, primaryButton_}) {
        button->setCursor(Qt::PointingHandCursor);
        controls->addWidget(button);
    }
    launch->addLayout(controls);

    configuration_ = new QFrame(this);
    configuration_->setObjectName("gameConfiguration");
    root->addWidget(configuration_);
    auto* layout = new QVBoxLayout(configuration_);
    layout->setContentsMargins(32, 20, 32, 24);
    layout->setSpacing(14);
    auto* header = new QHBoxLayout;
    title_ = new QLabel(configuration_);
    title_->setObjectName("heading");
    auto* close = new QPushButton(Text::tr("←  返回"), configuration_);
    close->setObjectName("closeGameSettings");
    close->setCursor(Qt::PointingHandCursor);
    header->addWidget(close);
    header->addSpacing(6);
    header->addWidget(title_, 1);
    layout->addLayout(header);
    connect(configure_, &QPushButton::clicked, this, [this] { showConfiguration(true); });
    connect(close, &QPushButton::clicked, this, [this] { showConfiguration(false); });
    auto* backToLibrary = new QShortcut(QKeySequence(Qt::Key_Escape), launcher_);
    connect(backToLibrary, &QShortcut::activated, this, &GamePage::backRequested);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), configuration_);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, [this] { showConfiguration(false); });

    auto* actionGroup = new QGroupBox(this);
    actionGroup->setObjectName("actions");
    auto* buttons = new QHBoxLayout(actionGroup);
    regionBox_ = new QComboBox(actionGroup);
    regionBox_->addItem(Text::tr("国服"), "china");
    regionBox_->addItem(Text::tr("国际服"), "global");
    regionBox_->setAccessibleName(Text::tr("区服"));
    executableStatus_ = new QLabel(actionGroup);
    executableStatus_->setWordWrap(true);
    launchStatus_ = new QLabel(Text::tr("未启动"), actionGroup);
    launchStatus_->setObjectName("launchStatus");
    launchStatus_->setWordWrap(true);
    regionStatus_ = new QBoxLayout(QBoxLayout::LeftToRight);
    regionStatus_->addWidget(regionBox_, 0, Qt::AlignLeft);
    regionStatus_->addWidget(executableStatus_, 1);
    regionStatus_->addWidget(launchStatus_, 1);
    buttons->addLayout(regionStatus_, 1);
    preloadButton_ = new QPushButton(actionGroup);
    preloadButton_->setObjectName("predownload");
    connect(preloadButton_, &QPushButton::clicked, this, &GamePage::preloadRequested);
    buttons->addWidget(preloadButton_);
    layout->addWidget(actionGroup);

    auto* mainGroup = new QGroupBox(Text::tr("安装与版本"), this);
    auto* form = new QFormLayout(mainGroup);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setSpacing(8);
    form->setHorizontalSpacing(16);

    auto* pathRow = new QHBoxLayout;
    pathEdit_ = new QLineEdit(mainGroup);
    pathEdit_->setPlaceholderText(Text::tr("选择游戏安装目录（可执行文件所在目录）"));
    browseButton_ = new QPushButton(Text::tr("浏览…"), mainGroup);
    importButton_ = new QPushButton(Text::tr("导入已有安装"), mainGroup);
    pathRow->addWidget(pathEdit_, 1);
    pathRow->addWidget(browseButton_);
    pathRow->addWidget(importButton_);
    form->addRow(Text::tr("安装路径"), pathRow);

    auto* versionRow = new QHBoxLayout;
    versionStatus_ = new QLabel(Text::tr("尚未查询"), mainGroup);
    versionStatus_->setWordWrap(true);
    checkButton_ = new QPushButton(Text::tr("检查更新"), mainGroup);
    versionRow->addWidget(versionStatus_, 1);
    uninstallButton_ = new QPushButton(Text::tr("卸载游戏…"), mainGroup);
    uninstallButton_->setObjectName("uninstallGame");
    uninstallButton_->setFlat(true);
    connect(uninstallButton_, &QPushButton::clicked, this, &GamePage::uninstallRequested);
    versionRow->addWidget(uninstallButton_);
    versionRow->addWidget(checkButton_);
    form->addRow(Text::tr("游戏版本"), versionRow);

    auto* files = new QHBoxLayout;
    verifyStatus_ = new QLabel(Text::tr("尚未校验"), mainGroup);
    verifyStatus_->setWordWrap(true);
    verifyButton_ = new QPushButton(Text::tr("校验文件"), mainGroup);
    verifyButton_->setObjectName("verifyFiles");
    fallbackRepair_ = new QPushButton(Text::tr("手动修复…"), mainGroup);
    fallbackRepair_->setObjectName("fallbackRepair");
    fallbackRepair_->hide();
    connect(fallbackRepair_, &QPushButton::clicked, this, &GamePage::downloadRequested);
    clearPreload_ = new QPushButton(Text::tr("清理预下载"), mainGroup);
    connect(clearPreload_, &QPushButton::clicked, this, &GamePage::clearPreloadRequested);
    files->addWidget(verifyStatus_, 1);
    files->addWidget(clearPreload_);
    files->addWidget(fallbackRepair_);
    files->addWidget(verifyButton_);
    form->addRow(Text::tr("游戏文件"), files);

    downloadStatus_ = new QLabel(mainGroup);
    downloadStatus_->setObjectName("muted");
    downloadStatus_->setWordWrap(true);
    downloadStatus_->hide();
    form->addRow(downloadStatus_);

    auto* languages = new QHBoxLayout;
    voicePacks_ = new QLabel(Text::tr("待检测"), mainGroup);
    voicePacks_->setObjectName("muted");
    voicePacks_->setWordWrap(true);
    voiceButton_ = new QPushButton(Text::tr("管理语音包"), mainGroup);
    connect(voiceButton_, &QPushButton::clicked, this, &GamePage::manageVoicesRequested);
    languages->addWidget(voicePacks_, 1);
    languages->addWidget(voiceButton_);
    form->addRow(Text::tr("游戏语音"), languages);
    for (auto* row : {pathRow, versionRow, files, languages}) row->setSpacing(8);
    for (auto* button : {checkButton_, verifyButton_, fallbackRepair_, voiceButton_, importButton_})
        button->setMinimumWidth(130);
    layout->addWidget(mainGroup);

    // 高级：启动参数与环境变量
    auto* advanced = new QGroupBox(Text::tr("高级启动设置"), this);
    advanced->setObjectName("advanced");
    advanced->setCheckable(true);
    advanced->setChecked(false);
    advanced_ = advanced;
    auto* advancedOuter = new QVBoxLayout(advanced);
    auto* advancedBody = new QWidget(advanced);
    auto* advancedForm = new QFormLayout(advancedBody);
    advancedForm->setContentsMargins(0, 0, 0, 0);
    advancedForm->setVerticalSpacing(12);
    advancedForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    umuVersionBox_ = new QComboBox(advancedBody);
    protonVersionBox_ = new QComboBox(advancedBody);
    prefixEdit_ = new QLineEdit(advancedBody);
    prefixEdit_->setPlaceholderText(Text::tr("自动管理 · 按游戏和区服独立创建"));
    advancedForm->addRow(Text::tr("UMU 版本"), umuVersionBox_);
    advancedForm->addRow(Text::tr("DW-Proton 版本"), protonVersionBox_);
    advancedForm->addRow(Text::tr("Wine 前缀"), prefixEdit_);
    argsEdit_ = new QLineEdit(advancedBody);
    argsEdit_->setObjectName("launchArguments");
    argsEdit_->setPlaceholderText(Text::tr("用空格分隔，含空格的参数请加双引号"));
    advancedForm->addRow(Text::tr("启动参数"), argsEdit_);
    envEdit_ = new QPlainTextEdit(advancedBody);
    envEdit_->setPlaceholderText(Text::tr("每行一个 KEY=VALUE"));
    envEdit_->setMaximumHeight(90);
    advancedForm->addRow(Text::tr("环境变量"), envEdit_);
    advancedOuter->addWidget(advancedBody);
    advancedBody->setVisible(false);
    connect(advanced, &QGroupBox::toggled, advancedBody, &QWidget::setVisible);
    layout->addWidget(advanced);
    layout->addStretch();

    configuration_->hide();
    connect(primaryButton_, &QPushButton::clicked, this, [this] {
        if (lastState_ == GameProcess::State::Starting || lastState_ == GameProcess::State::Running)
            emit stopRequested();
        else if (action_ == GameAction::Ready)
            emit launchRequested();
        else if (action_ != GameAction::InvalidPath)
            emit downloadRequested();
    });
    auto* verifyMenu = new QMenu(verifyButton_);
    verifyMenu->setToolTipsVisible(true);
    auto* online = verifyMenu->addAction(Text::tr("校验游戏文件(推荐)"), this, [this] { emit verifyRequested(true); });
    online->setToolTip(Text::tr("联网获取官方清单，检查游戏本体和已识别的语音包"));
    verifyMenu->setDefaultAction(online);
    auto* offline = verifyMenu->addAction(Text::tr("离线校验"), this, [this] { emit verifyRequested(false); });
    offline->setToolTip(Text::tr("仅检查本地清单中的文件，通常不含语音包"));
    verifyButton_->setMenu(verifyMenu);
    verifyButton_->setProperty("hasMenu", true);
    setGameAction(GameAction::InvalidPath, false);
    connect(checkButton_, &QPushButton::clicked, this, &GamePage::versionCheckRequested);
    connect(browseButton_, &QPushButton::clicked, this, &GamePage::browseInstallDirRequested);
    connect(importButton_, &QPushButton::clicked, this, &GamePage::importRequested);

    auto markChanged = [this] {
        if (updating_) return;
        emit contentChanged();
    };
    connect(regionBox_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_) return;
        // 先把当前字段写回旧区服，再载入新区服。
        saveRegion(shownRegion_);
        shownRegion_ = region();
        loadRegion(shownRegion_);
        emit contentChanged();
    });
    connect(pathEdit_, &QLineEdit::textChanged, this, [this] {
        if (updating_) return;
        setVerifyStatus(Text::tr("尚未校验"), false);
        setDownloadProgress({});
        setVersionStatus(Text::tr("尚未查询"), true);
        setVoicePacks(Text::tr("未检测到"));
        emit installTargetChanged();
        emit contentChanged();
    });
    connect(prefixEdit_, &QLineEdit::textChanged, markChanged);
    connect(gamescopeBox_, &QCheckBox::toggled, markChanged);
    connect(argsEdit_, &QLineEdit::textChanged, markChanged);
    connect(envEdit_, &QPlainTextEdit::textChanged, markChanged);
    connect(umuVersionBox_, &QComboBox::currentIndexChanged, markChanged);
    connect(protonVersionBox_, &QComboBox::currentIndexChanged, markChanged);
}

void GamePage::showConfiguration(bool visible) {
    configuration_->setVisible(visible);
    launcher_->setVisible(!visible);
    if (visible) regionBox_->setFocus();
    else configure_->setFocus();
}

void GamePage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const bool compact = event->size().width() < 720;
    regionStatus_->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    regionStatus_->setSpacing(compact ? 4 : 14);
    const int margin = compact ? 16 : 32;
    configuration_->layout()->setContentsMargins(margin, 20, margin, 24);
    launcher_->layout()->setContentsMargins(margin, 20, margin, compact ? 32 : 46);
}

void GamePage::setGame(const GameDescriptor& game, const Settings& settings) {
    game_ = &game;
    gameId_ = game.id;
    updating_ = true;
    title_->setText(game.displayName + "  ·  " + Text::tr("管理游戏"));

    const GameConfig* config = settings.findGameConfig(game.id);
    setComponentVersions(settings, config);
    pendingRegions_ = config != nullptr ? config->regions : QMap<QString, RegionConfig>{};
    for (const Region region : {Region::China, Region::Global}) {
        if (!pendingRegions_.contains(regionId(region))) {
            pendingRegions_[regionId(region)] = settings.regionConfig(game, region);
        }
    }
    pendingArgs_ = config != nullptr ? config->extraArgs : QStringList{};
    pendingEnv_ = config != nullptr ? config->environment : QMap<QString, QString>{};
    gamescopeAvailable_ = !QStandardPaths::findExecutable("gamescope").isEmpty();
    cursorPreference_ = !config || config->gamescope;
    gamescopeBox_->setChecked(gamescopeAvailable_ && cursorPreference_);
    const QString hint = gamescopeAvailable_ ? Text::tr("通过 Gamescope 全屏启动并锁定鼠标，下次启动游戏生效。")
                                             : Text::tr("未安装 Gamescope，暂时无法锁定鼠标。");
    gamescopeBox_->setToolTip(hint);
    gamescopeBox_->setAccessibleDescription(hint);
    setBusy(busy_);

    shownRegion_ = config != nullptr ? config->region : Region::China;
    regionBox_->setCurrentIndex(shownRegion_ == Region::China ? 0 : 1);
    loadRegion(shownRegion_);

    QStringList envLines;
    for (auto it = pendingEnv_.cbegin(); it != pendingEnv_.cend(); ++it) {
        envLines << it.key() + "=" + it.value();
    }
    envEdit_->setPlainText(envLines.join('\n'));
    QStringList display;
    for (QString arg : pendingArgs_) {
        if (arg.isEmpty() || arg.contains(' ') || arg.contains('\t') || arg.contains('"')) {
            arg.replace("\\", "\\\\").replace("\"", "\\\"");
            arg = '"' + arg + '"';
        }
        display << arg;
    }
    argsEdit_->setText(display.join(' '));
    updating_ = false;
}

Region GamePage::region() const {
    return regionBox_->currentData().toString() == "global" ? Region::Global : Region::China;
}

QString GamePage::installDir() const { return pathEdit_->text().trimmed(); }

QString GamePage::prefix() const {
    const QString path = prefixEdit_->text().trimmed();
    return path.isEmpty() ? paths::defaultPrefix(gameId_, shownRegion_) : path;
}

QString GamePage::language() const { return language_; }

void GamePage::setLanguage(const QString& id) {
    language_ = id;
    emit contentChanged();
}

bool GamePage::gamescope() const {
    // 组件暂不可用时，编辑其他设置也不覆盖原来的选择。
    return gamescopeAvailable_ ? gamescopeBox_->isChecked() : cursorPreference_;
}

QString GamePage::umuVersion() const { return umuVersionBox_->currentData().toString(); }

QString GamePage::protonVersion() const { return protonVersionBox_->currentData().toString(); }

void GamePage::setComponentVersions(const Settings& settings, const GameConfig* config) {
    auto fill = [](QComboBox* box, ComponentKind kind, const ComponentConfig& global, const QString& current) {
        box->clear();
        const auto status = global.path.isEmpty() ? QString() :
            componentAvailable(kind, global.path) ? Text::tr(" · 可用") : Text::tr(" · 不可用");
        box->addItem(Text::tr("跟随全局 · ") + componentVersionLabel(kind, global) + status, QString());
        for (const auto& entry : global.entries) {
            const auto label = entryLabel(kind, entry) + (entry.managed ? Text::tr(" · 本机安装") : Text::tr(" · 外部")) +
                               (componentAvailable(kind, entry.path) ? Text::tr(" · 可用") : Text::tr(" · 不可用"));
            box->addItem(label, entry.id);
            box->setItemData(box->count() - 1, entry.path, Qt::ToolTipRole);
        }
        if (!current.isEmpty() && box->findData(current) < 0)
            box->addItem(current + Text::tr(" · 不可用"), current);
        box->setCurrentIndex(current.isEmpty() ? 0 : box->findData(current));
    };
    fill(umuVersionBox_, ComponentKind::Umu, settings.umu, config ? config->umuVersion : QString());
    fill(protonVersionBox_, ComponentKind::Proton, settings.proton, config ? config->protonVersion : QString());
}

void GamePage::expandAdvanced() {
    advanced_->setChecked(true);
}

QStringList GamePage::extraArgs() const {
    // 未编辑时保留原数组，包括空参数和路径中的反斜杠。
    if (!argsEdit_->isModified()) return pendingArgs_;
    const QString text = argsEdit_->text();
    QStringList args;
    QString value;
    bool quoted = false;
    bool started = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch == '"') {
            quoted = !quoted;
            started = true;
        } else if (!quoted && ch.isSpace()) {
            if (started) args << value;
            value.clear();
            started = false;
        } else {
            if (quoted && ch == '\\' && i + 1 < text.size() &&
                (text.at(i + 1) == '"' || text.at(i + 1) == '\\')) ++i;
            value += text.at(i);
            started = true;
        }
    }
    if (started) args << value;
    return args;
}

QMap<QString, QString> GamePage::environment() const {
    QMap<QString, QString> result;
    for (const auto& line : envEdit_->toPlainText().split('\n')) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || !trimmed.contains('=')) continue;
        const int index = trimmed.indexOf('=');
        result.insert(trimmed.left(index).trimmed(), trimmed.mid(index + 1).trimmed());
    }
    return result;
}

void GamePage::saveRegion(Region region) {
    RegionConfig config;
    config.installDir = installDir();
    config.winePrefix = prefix();
    config.language = language();
    pendingRegions_[regionId(region)] = config;
}

void GamePage::loadRegion(Region region) {
    const bool wasUpdating = updating_;
    updating_ = true;
    setVerifyStatus(Text::tr("尚未校验"), false);
    setDownloadProgress({});
    setVersionStatus(Text::tr("尚未查询"), true);
    setVoicePacks(Text::tr("未检测到"));
    const RegionConfig config = pendingRegions_.value(regionId(region));
    pathEdit_->setText(config.installDir);
    setPrefix(config.winePrefix);
    language_ = config.language;
    updating_ = wasUpdating;
    emit installTargetChanged();
}

void GamePage::refreshFromSettings(const Settings& settings) {
    if (gameId_.isEmpty()) return;
    const QString current = gameId_;
    if (const auto* game = findGame(current); game != nullptr) setGame(*game, settings);
}

void GamePage::setVoicePacks(const QString& summary) { voicePacks_->setText(summary); }

void GamePage::setVersionStatus(const QString& text, bool ok) {
    versionStatus_->setText(text);
    Theme::tone(versionStatus_, !ok ? "bad" : text.startsWith(Text::tr("本地")) ? "good" : "quiet");
}

void GamePage::setRegion(Region region) {
    saveRegion(shownRegion_);
    shownRegion_ = region;
    updating_ = true;
    regionBox_->setCurrentIndex(region == Region::China ? 0 : 1);
    updating_ = false;
    loadRegion(region);
    emit contentChanged();
}

void GamePage::setInstallDir(const QString& dir) { pathEdit_->setText(dir); }

void GamePage::setPrefix(const QString& prefix) {
    prefixEdit_->setText(prefix == paths::defaultPrefix(gameId_, shownRegion_) ? QString() : prefix);
}

void GamePage::setExecutableStatus(const QString& text, bool ok) {
    executableStatus_->setText(text);
    if (!executableStatus_->isHidden()) primaryButton_->setToolTip(text);
    Theme::tone(executableStatus_, ok ? "good" : action_ == GameAction::Download ? "quiet" :
                action_ == GameAction::Update ? "warn" : "bad");
}

void GamePage::setVerifyStatus(const QString& text, bool ok, bool incomplete) {
    verificationIncomplete_ = incomplete;
    fallbackRepair_->setVisible(incomplete && action_ == GameAction::Ready);
    verifyStatus_->setText(text);
    const bool neutral = text == Text::tr("尚未校验") || text == Text::tr("校验中…");
    Theme::tone(verifyStatus_, neutral ? "quiet" : (ok ? "good" : "bad"));
}

void GamePage::setLaunchState(GameProcess::State state, const QString& summary) {
    lastState_ = state;
    if (!launchBlocked_) launchStatus_->setText(summary.isEmpty() ? GameProcess::stateText(state) : summary);
    setBusy(busy_);
    QString color = "quiet";
    switch (state) {
        case GameProcess::State::Running: color = "good"; break;
        case GameProcess::State::Starting:
        case GameProcess::State::Stopping: color = "warn"; break;
        case GameProcess::State::Failed: color = "bad"; break;
        default: break;
    }
    Theme::tone(launchStatus_, color);
}

QMap<QString, RegionConfig> GamePage::allRegions() const {
    QMap<QString, RegionConfig> result = pendingRegions_;
    RegionConfig current;
    current.installDir = installDir();
    current.winePrefix = prefix();
    current.language = language();
    result[regionId(shownRegion_)] = current;
    return result;
}

void GamePage::setDownloadProgress(const QString& text) {
    downloadStatus_->setText(text);
    downloadStatus_->setVisible(!text.isEmpty());
}

QString GamePage::actionName() const {
    switch (action_) {
        case GameAction::InvalidPath:
        case GameAction::Download: return Text::tr("下载");
        case GameAction::Update: return Text::tr("更新");
        case GameAction::Repair: return Text::tr("修复");
        case GameAction::Ready: return Text::tr("开始游戏");
    }
    return {};
}

void GamePage::setGameAction(GameAction action, bool executable) {
    action_ = action;
    executable_ = executable;
    fallbackRepair_->setVisible(verificationIncomplete_ && action == GameAction::Ready);
    setBusy(busy_);
}

void GamePage::setPreload(const QString& version, bool complete, bool cached) {
    upcoming_ = version;
    cached_ = cached;
    preloadButton_->setText(complete ? Text::tr("已预下载") : cached ? Text::tr("继续预下载") : Text::tr("预下载"));
    preloadButton_->setToolTip(Text::tr("版本 ") + version + Text::tr(" · 仅下载资源，不影响当前游戏"));
    preloadButton_->setEnabled(!complete);
    setBusy(busy_);
}

void GamePage::setPreloading(bool active) {
    preloading_ = active;
    setBusy(busy_);
}

void GamePage::setBusy(bool busy) {
    busy_ = busy;
    umuVersionBox_->setEnabled(!busy);
    protonVersionBox_->setEnabled(!busy);
    const bool stopping = lastState_ == GameProcess::State::Stopping;
    const bool active = lastState_ == GameProcess::State::Starting || lastState_ == GameProcess::State::Running || stopping;
    gamescopeBox_->setEnabled(gamescopeAvailable_ && !busy && !active && !launchBlocked_);
    const bool available = !busy && !active && !launchBlocked_ && action_ != GameAction::InvalidPath;
    const bool showProcess = active || launchBlocked_ || (lastState_ == GameProcess::State::Failed &&
                                                         action_ == GameAction::Ready);
    executableStatus_->setVisible(!showProcess);
    launchStatus_->setVisible(showProcess);
    primaryButton_->setToolTip(showProcess ? launchStatus_->text() : executableStatus_->text());
    primaryButton_->setText(stopping ? Text::tr("停止中…") : active ? Text::tr("停止") : actionName());
    preloadButton_->setVisible(!upcoming_.isEmpty() && action_ == GameAction::Ready && !busy && !launchBlocked_);
    clearPreload_->setVisible(cached_ && !busy);
    primaryButton_->setEnabled(available || (preloading_ && !active && !launchBlocked_ && action_ == GameAction::Ready) || (active && !stopping && !launchBlocked_));
    Theme::tone(primaryButton_, active && !stopping ? "bad" : "");
    fallbackRepair_->setEnabled(available && executable_);
    verifyButton_->setEnabled(available && (executable_ || action_ == GameAction::Repair));
    checkButton_->setEnabled(available && executable_);
    uninstallButton_->setVisible(executable_ && action_ != GameAction::InvalidPath);
    uninstallButton_->setEnabled(available && executable_);
    voiceButton_->setEnabled(available && executable_);
    regionBox_->setEnabled(!busy && !active);
    browseButton_->setEnabled(!busy && !active);
    importButton_->setEnabled(!busy && !active);
    pathEdit_->setReadOnly(busy || active);
    prefixEdit_->setReadOnly(busy || active);
}

void GamePage::setLaunchBlocked(bool blocked, const QString& reason) {
    launchBlocked_ = blocked;
    if (blocked) {
        launchStatus_->setText(reason.isEmpty() ? Text::tr("另一款游戏正在运行") : reason);
        Theme::tone(launchStatus_, "warn");
    }
    setBusy(busy_);
}

void GamePage::appendStatus(const QString& text) { verifyStatus_->setText(text); }

}  // namespace quaybolt
