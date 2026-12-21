#include "Language.h"
#include "SettingsPage.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QButtonGroup>
#include <QFrame>
#include <QStackedWidget>
#include <QScrollArea>
#include <QSpinBox>
#include <QShortcut>
#include <QPainter>

#include "Paths.h"
#include "Theme.h"

namespace quaybolt {

namespace {

void fillProxyModes(QComboBox* box) {
    box->addItem(Text::tr("继承环境代理"), "inherit");
    box->addItem(Text::tr("直连"), "direct");
    box->addItem(Text::tr("自定义代理"), "custom");
}

// 用同一张缩略布局表示三种配色，跟随系统时各显示一半。
QPixmap themePreview(const QString& mode) {
    QPixmap image(264, 152);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(Qt::NoPen);
    for (bool dark : {false, true}) {
        if (mode != "system" && mode != (dark ? "dark" : "light")) continue;
        p.save();
        if (mode == "system") p.setClipRect(dark ? 66 : 0, 0, 66, 76);
        p.setBrush(QColor(dark ? "#101620" : "#e4eaf4"));
        p.drawRoundedRect(0, 0, 132, 76, 7, 7);
        p.setBrush(QColor(dark ? "#202c40" : "#ffffff"));
        p.drawRoundedRect(7, 7, 118, 12, 3, 3);
        p.drawRoundedRect(7, 25, 35, 44, 3, 3);
        p.drawRoundedRect(48, 25, 77, 44, 3, 3);
        p.setBrush(QColor(dark ? "#7384a1" : "#b7c5d9"));
        for (int y : {42, 51, 60}) p.drawRoundedRect(13, y, 21, 3, 1, 1);
        p.drawRoundedRect(55, 32, 36, 4, 2, 2);
        p.drawRoundedRect(55, 41, 57, 3, 1, 1);
        p.setBrush(QColor("#3872df"));
        p.drawRoundedRect(12, 31, 25, 6, 2, 2);
        p.drawRoundedRect(89, 53, 29, 10, 3, 3);
        p.restore();
    }
    image.setDevicePixelRatio(2);
    return image;
}

}  // namespace

SettingsPage::SettingsPage(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(32, 24, 32, 24);
    // 内容超出视口时出现滚动条，而不是压缩控件。
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setSpacing(12);

    auto* title = new QLabel(Text::tr("启动器设置"), this);
    title->setObjectName("heading");
    auto* heading = new QHBoxLayout;
    auto* back = new QPushButton(Text::tr("←  返回"), this);
    back->setObjectName("backFromSettings");
    back->setCursor(Qt::PointingHandCursor);
    heading->addWidget(back);
    heading->addSpacing(6);
    heading->addWidget(title, 1);
    connect(back, &QPushButton::clicked, this, &SettingsPage::backRequested);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WindowShortcut);
    connect(escape, &QShortcut::activated, this, &SettingsPage::backRequested);
    auto* save = new QPushButton(Text::tr("保存设置"), this);
    save_ = save;
    save->setObjectName("primary");
    save->setMinimumWidth(115);
    auto savePolicy = save->sizePolicy();
    savePolicy.setRetainSizeWhenHidden(true);
    save->setSizePolicy(savePolicy);
    heading->addWidget(save);
    layout->addLayout(heading);

    body_ = new QWidget(this);
    auto* body = new QHBoxLayout(body_);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(22);
    layout->addWidget(body_, 1);
    auto* sidebar = new QFrame(this);
    sidebar->setObjectName("settingsSidebar");
    sidebar->setMinimumWidth(150);
    auto* menu = new QVBoxLayout(sidebar);
    menu->setContentsMargins(10, 14, 10, 14);
    menu->setSpacing(4);
    auto* navigation = new QButtonGroup(sidebar);
    auto* pages = new QStackedWidget(this);
    body->addWidget(sidebar);
    body->addWidget(pages, 1);
    auto section = [&](const QString& name) {
        auto* label = new QLabel(name, sidebar);
        label->setObjectName("sectionLabel");
        menu->addWidget(label);
    };
    auto addPage = [&](const QString& id, const QString& name) {
        auto* button = new QPushButton(name, sidebar);
        button->setObjectName("settings-" + id);
        button->setCursor(Qt::PointingHandCursor);
        button->setCheckable(true);
        menu->addWidget(button);
        auto* scroll = new QScrollArea(pages);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto* page = new QWidget;
        auto* column = new QVBoxLayout(page);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSizeConstraint(QLayout::SetMinimumSize);
        column->setSpacing(16);
        scroll->setWidget(page);
        const int index = pages->addWidget(scroll);
        navigation->addButton(button, index);
        button->setChecked(index == 0);
        return column;
    };
    section(Text::tr("常用设置"));
    auto* general = addPage("library", Text::tr("游戏库"));
    auto* appearance = addPage("appearance", Text::tr("外观"));
    auto* network = addPage("network", Text::tr("网络代理"));
    menu->addSpacing(16);
    section(Text::tr("兼容组件"));
    auto componentPage = [&](ComponentKind kind) {
        auto* container = addPage(componentKindId(kind), componentKindDisplayName(kind));
        auto* page = new ComponentPage(kind, this);
        container->addWidget(page);
        connect(page, &ComponentPage::changeRequested, this, &SettingsPage::componentChangeRequested);
        connect(page, &ComponentPage::recommended, this, &SettingsPage::installRecommendedRequested);
        connect(page, &ComponentPage::archive, this, &SettingsPage::installFromFileRequested);
        connect(page, &ComponentPage::link, this, &SettingsPage::installFromUrlRequested);
        return page;
    };
    umu_ = componentPage(ComponentKind::Umu);
    proton_ = componentPage(ComponentKind::Proton);
    menu->addStretch();
    auto* version = new QLabel("Quaybolt v" + QCoreApplication::applicationVersion(), sidebar);
    version->setObjectName("muted");
    version->setAlignment(Qt::AlignCenter);
    menu->addWidget(version);
    connect(navigation, &QButtonGroup::idClicked, pages, &QStackedWidget::setCurrentIndex);
    connect(navigation, &QButtonGroup::idClicked, this, [navigation, save](int index) {
        const auto name = navigation->button(index)->objectName();
        save->setVisible(name == "settings-library" || name == "settings-network");
    });

    auto* colors = new QGroupBox(Text::tr("外观模式"));
    auto* colorLayout = new QVBoxLayout(colors);
    auto* choices = new QHBoxLayout;
    choices->setSpacing(12);
    themes_ = new QButtonGroup(colors);
    auto addTheme = [&](const QString& id, const QString& text) {
        auto* button = new QPushButton(Theme::icon(id), text, colors);
        button->setObjectName("theme-" + id);
        button->setProperty("themeChoice", true);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        auto* preview = new QLabel(button);
        preview->setPixmap(themePreview(id));
        preview->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* previewLayout = new QVBoxLayout(button);
        previewLayout->setContentsMargins(8, 12, 8, 42);
        previewLayout->addWidget(preview, 0, Qt::AlignCenter);
        themes_->addButton(button);
        choices->addWidget(button, 1);
        connect(button, &QPushButton::clicked, this, [this, id] { emit themeSelected(id); });
    };
    addTheme("system", Text::tr("跟随系统"));
    addTheme("light", Text::tr("浅色"));
    addTheme("dark", Text::tr("深色"));
    colorLayout->addLayout(choices);
    auto* note = new QLabel(Text::tr("选择后自动保存。跟随系统时，窗口会随桌面配色切换。"));
    note->setObjectName("muted");
    note->setWordWrap(true);
    colorLayout->addWidget(note);
    appearance->addWidget(colors);
    auto* languageGroup = new QGroupBox(Text::tr("界面语言"));
    auto* languages = new QVBoxLayout(languageGroup);
    language_ = new QComboBox(languageGroup);
    language_->setObjectName("uiLanguage");
    language_->setAccessibleName(languageGroup->title());
    language_->addItem(Text::tr("跟随系统"), "system");
    language_->addItem("简体中文", "zh");
    language_->addItem("English", "en");
    language_->addItem("日本語", "ja");
    language_->addItem("한국어", "ko");
    languages->addWidget(language_, 0, Qt::AlignLeft);
    auto* languageHint = new QLabel(Text::tr("自动保存，重启启动器后生效。首次安装游戏时会同时下载对应的语音包。"));
    languageHint->setWordWrap(true);
    languageHint->setObjectName("muted");
    languages->addWidget(languageHint);
    connect(language_, &QComboBox::activated, this, [this](int index) {
        emit languageSelected(language_->itemData(index).toString());
    });
    appearance->addWidget(languageGroup);
    appearance->addStretch();

    // 游戏库
    auto* libraryGroup = new QGroupBox(Text::tr("游戏库"), this);
    auto* libraryForm = new QFormLayout(libraryGroup);
    auto* libraryRow = new QHBoxLayout;
    libraryRoot_ = new QLineEdit(libraryGroup);
    auto* libraryBrowse = new QPushButton(Text::tr("浏览…"), libraryGroup);
    libraryRow->addWidget(libraryRoot_, 1);
    libraryRow->addWidget(libraryBrowse);
    libraryForm->addRow(Text::tr("游戏库目录"), libraryRow);
    auto* hint = new QLabel(Text::tr("选择 games 目录可直接复用，选择其他目录会在其中创建 games 子目录。"), libraryGroup);
    hint->setWordWrap(true);
    hint->setObjectName("muted");
    libraryForm->addRow("", hint);
    general->addWidget(libraryGroup);

    auto* cacheGroup = new QGroupBox(Text::tr("着色器缓存"), this);
    auto* cacheForm = new QFormLayout(cacheGroup);
    shaderCache_ = new QSpinBox(cacheGroup);
    shaderCache_->setObjectName("shaderCacheGiB");
    shaderCache_->setRange(0, Settings::maxShaderCacheGiB);
    shaderCache_->setSuffix(" GiB");
    shaderCache_->setSpecialValueText(Text::tr("系统默认"));
    shaderCache_->setValue(Settings::defaultShaderCacheGiB);
    shaderCache_->setFixedWidth(148);
    cacheForm->addRow(Text::tr("缓存上限"), shaderCache_);
    auto* cacheHint = new QLabel(Text::tr("每款游戏的每个区服单独保存，按需占用空间。调到 0 可恢复系统默认。") +
                                 Text::tr("保存后下次启动游戏生效。"), cacheGroup);
    cacheHint->setObjectName("muted");
    cacheHint->setWordWrap(true);
    cacheForm->addRow("", cacheHint);
    general->addWidget(cacheGroup);
    general->addStretch();

    // 代理
    auto* proxyGroup = new QGroupBox(Text::tr("网络与代理"), this);
    auto* proxyForm = new QFormLayout(proxyGroup);

    auto* componentProxyRow = new QHBoxLayout;
    componentProxyMode_ = new QComboBox(proxyGroup);
    fillProxyModes(componentProxyMode_);
    componentProxyUrl_ = new QLineEdit(proxyGroup);
    componentProxyUrl_->setPlaceholderText("http://127.0.0.1:7890");
    componentProxyUrl_->setEnabled(false);
    componentProxyRow->addWidget(componentProxyMode_);
    componentProxyRow->addWidget(componentProxyUrl_, 1);
    proxyForm->addRow(Text::tr("组件下载代理"), componentProxyRow);

    auto* gameProxyRow = new QHBoxLayout;
    gameProxyMode_ = new QComboBox(proxyGroup);
    fillProxyModes(gameProxyMode_);
    gameProxyUrl_ = new QLineEdit(proxyGroup);
    gameProxyUrl_->setPlaceholderText("http://127.0.0.1:7890");
    gameProxyUrl_->setEnabled(false);
    gameProxyRow->addWidget(gameProxyMode_);
    gameProxyRow->addWidget(gameProxyUrl_, 1);
    proxyForm->addRow(Text::tr("游戏下载代理"), gameProxyRow);

    auto* proxyHint = new QLabel(Text::tr("组件代理用于兼容组件下载。游戏代理用于查询版本、校验和下载游戏资源。"), proxyGroup);
    proxyHint->setWordWrap(true);
    proxyHint->setObjectName("muted");
    proxyForm->addRow("", proxyHint);
    network->addWidget(proxyGroup);
    network->addStretch();
    for (auto* row : {libraryRow, componentProxyRow, gameProxyRow}) row->setSpacing(8);
    for (auto* form : {libraryForm, cacheForm, proxyForm}) {
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(10);
        for (int row = 0; row < form->rowCount(); ++row) {
            if (auto* label = form->itemAt(row, QFormLayout::LabelRole))
                label->widget()->setMinimumWidth(fontMetrics().horizontalAdvance(Text::tr("组件下载代理")));
        }
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }

    connect(libraryBrowse, &QPushButton::clicked, this, &SettingsPage::libraryBrowseRequested);
    connect(save, &QPushButton::clicked, this, &SettingsPage::saveRequested);

    connect(componentProxyMode_, &QComboBox::currentIndexChanged, this, [this](int) {
        componentProxyUrl_->setEnabled(componentProxyMode_->currentData().toString() == "custom");
    });
    connect(gameProxyMode_, &QComboBox::currentIndexChanged, this, [this](int) {
        gameProxyUrl_->setEnabled(gameProxyMode_->currentData().toString() == "custom");
    });

    // 任意输入变化都标记为未保存，避免切页时被静默覆盖。
    const auto markDirty = [this] { dirty_ = true; };
    for (QLineEdit* edit : {libraryRoot_, componentProxyUrl_, gameProxyUrl_}) {
        connect(edit, &QLineEdit::textChanged, this, markDirty);
    }
    connect(shaderCache_, &QSpinBox::valueChanged, this, markDirty);
    connect(componentProxyMode_, &QComboBox::currentIndexChanged, this, markDirty);
    connect(gameProxyMode_, &QComboBox::currentIndexChanged, this, markDirty);

}

void SettingsPage::setEditingEnabled(bool enabled) {
    body_->setEnabled(enabled);
    save_->setEnabled(enabled);
}

void SettingsPage::setSettings(const Settings& settings) {
    language_->setCurrentIndex(language_->findData(settings.uiLanguage));
    for (auto* button : themes_->buttons())
        button->setChecked(button->objectName() == "theme-" + settings.theme);
    umu_->refresh(settings);
    proton_->refresh(settings);
    // 有未保存编辑时不覆盖用户输入；保存成功后会清除 dirty 标记。
    if (dirty_) return;
    libraryRoot_->setText(settings.libraryRoot);
    shaderCache_->setValue(settings.shaderCacheGiB);
    componentProxyMode_->setCurrentIndex(
        componentProxyMode_->findData(proxyModeId(settings.componentProxy.mode)));
    componentProxyUrl_->setText(settings.componentProxy.url);
    componentProxyUrl_->setEnabled(settings.componentProxy.mode == ProxyMode::Custom);
    gameProxyMode_->setCurrentIndex(gameProxyMode_->findData(proxyModeId(settings.gameProxy.mode)));
    gameProxyUrl_->setText(settings.gameProxy.url);
    gameProxyUrl_->setEnabled(settings.gameProxy.mode == ProxyMode::Custom);
    dirty_ = false;
}

void SettingsPage::setLibraryRoot(const QString& path) { libraryRoot_->setText(path); }

void SettingsPage::applyTo(Settings& settings) const {
    settings.libraryRoot = libraryRoot_->text().trimmed();
    settings.shaderCacheGiB = shaderCache_->value();
    settings.componentProxy.mode =
        parseProxyMode(componentProxyMode_->currentData().toString()).value_or(ProxyMode::Inherit);
    settings.componentProxy.url = componentProxyUrl_->text().trimmed();
    settings.gameProxy.mode =
        parseProxyMode(gameProxyMode_->currentData().toString()).value_or(ProxyMode::Inherit);
    settings.gameProxy.url = gameProxyUrl_->text().trimmed();
}

}  // namespace quaybolt
