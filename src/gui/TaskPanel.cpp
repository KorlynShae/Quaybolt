#include "Language.h"
#include "TaskPanel.h"
#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTextCursor>
#include "Paths.h"
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSpinBox>
#include <QLocale>
#include <QVBoxLayout>

namespace quaybolt {

TaskPanel::TaskPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("taskPanel");
    setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(32, 8, 32, 8);
    layout->setSpacing(6);

    auto* header = new QHBoxLayout;
    title_ = new QLabel(Text::tr("任务"), this);
    QFont titleFont = title_->font();
    titleFont.setBold(true);
    title_->setFont(titleFont);
    status_ = new QLabel(Text::tr("空闲"), this);
    status_->setObjectName("taskStatus");
    status_->setWordWrap(true);
    cancel_ = new QPushButton(Text::tr("取消"), this);
    cancel_->setEnabled(false);
    cancel_->setVisible(false);
    header->addWidget(title_);
    header->addSpacing(8);
    header->addWidget(status_, 1);
    taskButton_ = new QPushButton(Text::tr("任务日志"), this);
    launchButton_ = new QPushButton(Text::tr("启动日志"), this);
    collapse_ = new QPushButton(Text::tr("收起"), this);
    collapse_->setAccessibleName(Text::tr("收起日志"));
    for (auto* button : {taskButton_, launchButton_, collapse_}) {
        button->setFlat(true);
        button->setCheckable(button != collapse_);
        header->addWidget(button);
    }
    header->addWidget(cancel_);
    layout->addLayout(header);

    progress_ = new QProgressBar(this);
    progress_->setRange(0, 100);
    progress_->setValue(0);
    progress_->setTextVisible(false);
    progress_->setVisible(false);
    layout->addWidget(progress_);

    transfer_ = new QWidget(this);
    auto* controls = new QHBoxLayout(transfer_);
    controls->setContentsMargins(0, 0, 0, 0);
    speed_ = new QLabel(transfer_);
    limit_ = new QSpinBox(transfer_);
    limit_->setRange(0, 1048576);
    limit_->setSuffix(" KiB/s");
    limit_->setSpecialValueText(Text::tr("不限速"));
    limit_->setSingleStep(1024);
    pause_ = new QPushButton(Text::tr("暂停"), transfer_);
    pause_->setCheckable(true);
    controls->addWidget(speed_, 1);
    controls->addWidget(new QLabel(Text::tr("总限速"), transfer_));
    controls->addWidget(limit_);
    controls->addWidget(pause_);
    layout->addWidget(transfer_);
    transfer_->hide();
    connect(limit_, &QSpinBox::valueChanged, this, [this] { emit limitChanged(rateLimit()); });
    connect(pause_, &QPushButton::toggled, this, [this](bool paused) {
        pause_->setText(paused ? Text::tr("继续") : Text::tr("暂停"));
        speed_->setText(paused ? Text::tr("已暂停") : Text::tr("正在计算速度…"));
        emit pauseRequested(paused);
    });

    logs_ = new QStackedWidget(this);
    logs_->setFixedHeight(164);
    layout->addWidget(logs_);
    log_ = new QPlainTextEdit(logs_);
    log_->setObjectName("taskLog");
    log_->setMaximumBlockCount(2000);
    QFile history(paths::logDir() + "/tasks.log");
    if (QFileInfo(history).isFile() && !QFileInfo(history).isSymLink() && history.open(QIODevice::ReadOnly)) {
        if (history.size() > 256 * 1024) {
            history.seek(history.size() - 256 * 1024);
            history.readLine();
        }
        log_->setPlainText(QString::fromUtf8(history.readAll()).trimmed());
        log_->moveCursor(QTextCursor::End);
    }
    log_->setPlaceholderText(Text::tr("暂无任务日志。下载、校验等任务的记录会显示在这里。"));
    launchLog_ = new QPlainTextEdit(logs_);
    launchLog_->setObjectName("launchLog");
    launchLog_->setMaximumBlockCount(20000);
    launchLog_->setPlaceholderText(Text::tr("暂无启动日志。启动游戏后，运行记录会显示在这里。"));
    for (auto* view : {log_, launchLog_}) {
        view->setReadOnly(true);
        logs_->addWidget(view);
    }
    selectLog(nullptr);
    connect(taskButton_, &QPushButton::clicked, this, [this] { selectLog(log_); });
    connect(launchButton_, &QPushButton::clicked, this, &TaskPanel::showLaunchLog);
    connect(collapse_, &QPushButton::clicked, this, [this] { selectLog(nullptr); });
    connect(cancel_, &QPushButton::clicked, this, &TaskPanel::cancelRequested);
}

void TaskPanel::selectLog(QPlainTextEdit* view) {
    taskButton_->setChecked(view == log_);
    launchButton_->setChecked(view == launchLog_);
    collapse_->setVisible(view != nullptr);
    if (view) logs_->setCurrentWidget(view);
    logs_->setVisible(view != nullptr);
}

bool TaskPanel::launchLogOpen() const { return launchButton_->isChecked(); }

void TaskPanel::showLaunchLog() {
    selectLog(launchLog_);
    emit launchLogRequested();
}

void TaskPanel::setLaunchLog(const QString& text) {
    launchLog_->setPlainText(text);
    launchLog_->moveCursor(QTextCursor::End);
}

void TaskPanel::appendLaunchLog(const QString& line) {
    launchLog_->appendPlainText(line);
}

void TaskPanel::begin(const QString& title, bool indeterminate) {
    title_->setText(title);
    appendLog("—— " + title + " ——");
    status_->setText(Text::tr("准备中…"));
    Theme::tone(status_, "quiet");
    progress_->setVisible(true);
    if (indeterminate) {
        progress_->setRange(0, 0);
    } else {
        progress_->setRange(0, 100);
        progress_->setValue(0);
    }
    cancel_->setVisible(true);
    cancel_->setEnabled(true);
}

void TaskPanel::setProgress(int percent) {
    if (progress_->maximum() == 0) progress_->setRange(0, 100);
    progress_->setValue(qBound(0, percent, 100));
}

void TaskPanel::setStatus(const QString& text, bool error) {
    status_->setText(text);
    Theme::tone(status_, error ? "bad" : "quiet");
}

void TaskPanel::appendLog(const QString& line) {
    static const QRegularExpression credentials(R"((\w+://)[^/\s@]+@)");
    static const QRegularExpression query(R"((https?://[^\s?]+)\?\S+)");
    QString safe = line;
    safe.replace(credentials, "\\1***@").replace(query, "\\1?…");
    const QString entry = QString("[%1] %2").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"), safe);
    log_->appendPlainText(entry);
    if (paths::ensureDir(paths::logDir()).isEmpty()) return;
    const auto path = paths::logDir() + "/tasks.log";
    QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile())) return;
    if (info.size() >= 2 * 1024 * 1024) {
        const QString previous = path + ".1";
        if (QFileInfo::exists(previous) && !QFile::remove(previous)) return;
        if (!QFile::rename(path, previous)) return;
    }
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append, QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        file.write(entry.toUtf8() + '\n');
}

qint64 TaskPanel::rateLimit() const { return qint64(limit_->value()) * 1024; }

void TaskPanel::showTransfer(bool visible) {
    transfer_->setVisible(visible);
    pause_->setChecked(false);
    speed_->setText(Text::tr("正在计算速度…"));
}

void TaskPanel::transferStats(qint64 rate, qint64 seconds, bool paused) {
    if (paused || pause_->isChecked()) return;
    QString eta = seconds < 0 ? Text::tr("估算中") : QString("%1:%2:%3")
        .arg(seconds / 3600).arg(seconds / 60 % 60, 2, 10, QChar('0')).arg(seconds % 60, 2, 10, QChar('0'));
    speed_->setText(Text::tr("%1/s    预计剩余下载时间 %2").arg(QLocale().formattedDataSize(rate, 1), eta));
}

void TaskPanel::finish() {
    showTransfer(false);
    progress_->setVisible(false);
    cancel_->setVisible(false);
    cancel_->setEnabled(false);
}

void TaskPanel::setCancelEnabled(bool enabled) { cancel_->setEnabled(enabled); }

}  // namespace quaybolt
