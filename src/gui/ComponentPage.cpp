#include "Language.h"
#include "ComponentPage.h"

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QUrl>
#include <QVBoxLayout>
#include "Theme.h"

namespace quaybolt {

ComponentPage::ComponentPage(ComponentKind kind, QWidget* parent) : QWidget(parent), kind_(kind) {
    setObjectName(componentKindId(kind) + "Page");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    auto* heading = new QHBoxLayout;
    auto* title = new QLabel(componentKindDisplayName(kind));
    title->setObjectName("componentHeading");
    heading->addWidget(title, 1);
    auto* add = new QPushButton(Text::tr("＋ 添加组件"));
    add->setObjectName("primary");
    add->setProperty("hasMenu", true);
    auto* menu = new QMenu(add);
    menu->addAction(Text::tr("添加已有组件…"), this, [this] { external(); });
    menu->addAction(Text::tr("从压缩包安装…"), this, [this] { install(false); });
    menu->addAction(Text::tr("从链接安装…"), this, [this] { install(true); });
    add->setMenu(menu);
    heading->addWidget(add);
    layout->addLayout(heading);

    list_ = new QVBoxLayout;
    list_->setSpacing(12);
    layout->addLayout(list_);

    auto* advanced = new QGroupBox(Text::tr("高级设置"), this);
    advanced->setObjectName("advanced");
    advanced->setCheckable(true);
    advanced->setChecked(false);
    auto* outer = new QVBoxLayout(advanced);
    auto* body = new QWidget(advanced);
    auto* inner = new QVBoxLayout(body);
    inner->setContentsMargins(0, 0, 0, 0);
    auto* hint = new QLabel(Text::tr("只影响后续安装。已有组件保留在原位置。"));
    hint->setWordWrap(true);
    hint->setObjectName("muted");
    inner->addWidget(hint);
    root_ = new QLabel;
    root_->setTextFormat(Qt::PlainText);
    root_->setWordWrap(true);
    root_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    inner->addWidget(root_);
    auto* actions = new QHBoxLayout;
    auto* change = new QPushButton(Text::tr("更改目录…"));
    auto* reset = new QPushButton(Text::tr("恢复默认目录"));
    actions->addWidget(change);
    actions->addWidget(reset);
    actions->addStretch();
    inner->addLayout(actions);
    outer->addWidget(body);
    body->hide();
    connect(advanced, &QGroupBox::toggled, body, &QWidget::setVisible);
    connect(change, &QPushButton::clicked, this, [this] {
        auto dir = QFileDialog::getExistingDirectory(this, Text::tr("选择新版本的安装目录"), componentRoot(kind_, installRoot_));
        if (!dir.isEmpty()) emit changeRequested({kind_, ComponentChange::Root, {}, dir});
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        emit changeRequested({kind_, ComponentChange::Root, {}, {}});
    });
    layout->addWidget(advanced);
    layout->addStretch();
}

void ComponentPage::external(const QString& id) {
    const auto path = kind_ == ComponentKind::Umu ?
        QFileDialog::getOpenFileName(this, Text::tr("选择 umu-run 可执行文件"), QDir::homePath()) :
        QFileDialog::getExistingDirectory(this, Text::tr("选择包含 proton 的版本目录"));
    if (!path.isEmpty()) emit changeRequested({kind_, ComponentChange::External, id, path});
}

void ComponentPage::install(bool online) {
    QString file;
    if (!online) {
        file = QFileDialog::getOpenFileName(this, Text::tr("选择组件压缩包"), QDir::homePath(),
                                            Text::tr("压缩包 (*.tar *.tar.gz *.tgz *.tar.xz *.zip);;所有文件 (*)"));
        if (file.isEmpty()) return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(Text::tr("安装 ") + componentKindDisplayName(kind_));
    dialog.setMinimumWidth(470);
    auto* form = new QFormLayout(&dialog);
    auto* source = new QLineEdit(file);
    source->setReadOnly(!online);
    source->setPlaceholderText("https://…");
    form->addRow(online ? Text::tr("下载地址") : Text::tr("压缩包"), source);
    auto* version = new QLineEdit;
    version->setPlaceholderText(Text::tr("留空则从文件名推断"));
    form->addRow(Text::tr("版本"), version);
    auto* hash = new QLineEdit;
    hash->setPlaceholderText(online ? Text::tr("必填，64 位十六进制") : Text::tr("可选"));
    form->addRow("SHA256", hash);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* start = buttons->addButton(Text::tr("安装"), QDialogButtonBox::AcceptRole);
    auto validate = [=] {
        const QUrl url(source->text().trimmed());
        static const QRegularExpression sha("^[0-9a-fA-F]{64}$");
        start->setEnabled((!online || (url.isValid() && !url.host().isEmpty() &&
                           (url.scheme() == "https" || url.scheme() == "http"))) &&
                          ((!online && hash->text().trimmed().isEmpty()) || sha.match(hash->text().trimmed()).hasMatch()));
    };
    connect(hash, &QLineEdit::textChanged, &dialog, validate);
    connect(source, &QLineEdit::textChanged, &dialog, validate);
    validate();
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    if (online) emit link(kind_, source->text().trimmed(), hash->text().trimmed(), version->text().trimmed());
    else emit archive(kind_, file, hash->text().trimmed(), version->text().trimmed());
}

QWidget* ComponentPage::entryRow(const ComponentEntry& item, bool current, bool used) {
    auto* row = new QWidget;
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 2, 0, 2);
    line->setSpacing(12);
    const auto version = entryLabel(kind_, item);
    auto* title = new QLabel(version);
    title->setTextFormat(Qt::PlainText);
    title->setToolTip(item.path);
    title->setWordWrap(true);
    title->setObjectName(componentKindId(kind_) + (current ? "Current" : "Version"));
    auto* identity = new QVBoxLayout;
    identity->setSpacing(3);
    identity->addWidget(title);
    auto* location = new QLabel;
    location->setObjectName("componentLocation");
    location->setTextFormat(Qt::PlainText);
    location->setText(location->fontMetrics().elidedText(item.path, Qt::ElideMiddle, 172));
    location->setToolTip(item.path);
    identity->addWidget(location);
    line->addLayout(identity, 1);
    auto* origin = new QLabel(item.managed ? Text::tr("启动器安装") : Text::tr("外部添加"));
    origin->setObjectName("muted");
    line->addWidget(origin);
    const bool ready = componentAvailable(kind_, item.path);
    auto* status = new QLabel(ready ? Text::tr("可用") : Text::tr("失效"));
    Theme::tone(status, ready ? "good" : "bad");
    line->addWidget(status);
    auto* use = new QPushButton(!ready ? Text::tr("重新定位") : current ? Text::tr("使用中") : Text::tr("使用"));
    use->setEnabled(!current || !ready);
    use->setMinimumWidth(78);
    connect(use, &QPushButton::clicked, this, [this, ready, id = item.id] {
        if (!ready) external(id);
        else emit changeRequested({kind_, ComponentChange::Select, id, {}});
    });
    line->addWidget(use);
    auto* more = new QPushButton(Text::tr("更多"));
    more->setProperty("hasMenu", true);
    auto* menu = new QMenu(more);
    more->setMenu(menu);
    menu->addAction(Text::tr("查看路径"), this, [this, item] {
        QMessageBox box(QMessageBox::Information, Text::tr("组件路径"), item.path, QMessageBox::Ok, this);
        box.setTextFormat(Qt::PlainText);
        box.exec();
    });
    const auto folder = kind_ == ComponentKind::Umu ? QFileInfo(item.path).absolutePath() : item.path;
    menu->addAction(Text::tr("打开目录"), this, [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
    menu->addSeparator();
    auto* remove = menu->addAction(Text::tr("从列表移除"), this, [this, item] {
        emit changeRequested({kind_, ComponentChange::Remove, item.id, {}});
    });
    remove->setEnabled(!used);
    if (item.managed) {
        auto* trash = menu->addAction(Text::tr("移至回收站…"), this, [this, item, folder] {
            QMessageBox box(QMessageBox::Warning, Text::tr("删除组件"), Text::tr("将整个版本目录移至回收站？\n") + folder,
                            QMessageBox::Yes | QMessageBox::Cancel, this);
            box.setDefaultButton(QMessageBox::Cancel);
            box.setTextFormat(Qt::PlainText);
            if (box.exec() == QMessageBox::Yes)
                emit changeRequested({kind_, ComponentChange::Trash, item.id, {}});
        });
        trash->setEnabled(!used);
    }
    if (used) more->setToolTip(Text::tr("全局或游戏正在使用，切换版本后才能移除"));
    line->addWidget(more);
    return row;
}

void ComponentPage::refresh(const Settings& settings) {
    const auto& config = kind_ == ComponentKind::Umu ? settings.umu : settings.proton;
    installRoot_ = config.installRoot;
    root_->setText(Text::tr("安装目录  ") + componentRoot(kind_, installRoot_));
    while (auto* child = list_->takeAt(0)) {
        child->widget()->hide();
        child->widget()->setParent(nullptr);
        child->widget()->deleteLater();
        delete child;
    }
    auto group = [&](const QString& text) {
        auto* frame = new QGroupBox(text);
        list_->addWidget(frame);
        return new QVBoxLayout(frame);
    };
    auto* current = group(Text::tr("当前使用"));
    if (config.currentId.isEmpty()) {
        auto* hint = new QLabel(Text::tr("尚未选择版本，请安装推荐版或添加已有组件。"));
        hint->setWordWrap(true);
        current->addWidget(hint);
    }
    QVBoxLayout* others = nullptr;
    const auto* release = recommendedRelease(kind_);
    bool available = false;
    for (const auto& entry : config.entries) {
        const bool selected = entry.id == config.currentId;
        auto* row = entryRow(entry, selected, componentInUse(settings, kind_, entry.id));
        if (selected) current->addWidget(row);
        else {
            if (!others) others = group(Text::tr("其他版本"));
            others->addWidget(row);
        }
        if (entry.version == release->version && componentAvailable(kind_, entry.path)) available = true;
    }
    if (!available) {
        auto* line = new QHBoxLayout;
        group(Text::tr("可安装"))->addLayout(line);
        line->addWidget(new QLabel(release->version + Text::tr("  ·  推荐版")), 1);
        line->addWidget(new QLabel(QLocale().formattedDataSize(release->size)));
        auto* install = new QPushButton(Text::tr("安装"));
        if (QDir(componentRoot(kind_, installRoot_)).exists(release->version)) {
            install->setText(Text::tr("目录已占用"));
            install->setEnabled(false);
            install->setToolTip(Text::tr("请在高级设置中更改安装目录，或从已有目录添加组件"));
        }
        connect(install, &QPushButton::clicked, this, [this] { emit recommended(kind_); });
        line->addWidget(install);
    }
}
}
