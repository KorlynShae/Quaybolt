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
#include "ToggleSwitch.h"
#include <QDoubleSpinBox>
#include <QScrollBar>
#include <QLocale>
#include <QVBoxLayout>

namespace quaybolt {

namespace {
constexpr qint64 MiB = 1024 * 1024;

// 只限制界面文本，保留文件中的原始输出。避免一条无换行输出占用大量内存。
QString displayText(const QString& text) {
    constexpr int limit = 4096;
    if (text.size() <= limit) return text;
    QStringList lines = text.split('\n');
    for (auto& line : lines) {
        if (line.size() > limit) line = line.left(limit / 2 - 2) + " … " + line.right(limit / 2 - 1);
    }
    return lines.join('\n');
}

void appendEntry(QPlainTextEdit* view, const QString& text) {
    auto* bar = view->verticalScrollBar();
    const bool atEnd = bar->value() == bar->maximum();
    view->appendPlainText(displayText(text));
    if (atEnd) bar->setValue(bar->maximum());
}
}

TaskPanel::TaskPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("taskPanel");
    hide();
    setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(6);

    auto* header = new QHBoxLayout;
    title_ = new QLabel(Text::tr("任务"), this);
    QFont titleFont = title_->font();
    titleFont.setBold(true);
    title_->setFont(titleFont);
    status_ = new QLabel(Text::tr("空闲"), this);
    status_->setObjectName("taskStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status_->setMaximumHeight(3 * status_->fontMetrics().lineSpacing() + 6);
    cancel_ = new QPushButton(Text::tr("取消"), this);
    cancel_->setEnabled(false);
    cancel_->setVisible(false);
    header->addWidget(title_);
    header->addSpacing(8);
    header->addWidget(status_, 1);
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
    speed_->setWordWrap(true);
    limitEnabled_ = new ToggleSwitch(Text::tr("总限速"), transfer_);
    limitEnabled_->setObjectName("downloadLimitEnabled");
    limit_ = new QDoubleSpinBox(transfer_);
    limit_->setObjectName("downloadLimit");
    limit_->setAccessibleName(Text::tr("总限速") + " (MiB/s)");
    limit_->setDecimals(2);
    limit_->setRange(0.01, 1024);
    limit_->setValue(10);
    limit_->setEnabled(false);
    limit_->setKeyboardTracking(false);
    limit_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    limit_->setAlignment(Qt::AlignCenter);
    pause_ = new QPushButton(Text::tr("暂停"), transfer_);
    pause_->setCheckable(true);
    controls->addWidget(speed_, 1);
    controls->addWidget(limitEnabled_);
    controls->addWidget(limit_);
    controls->addWidget(new QLabel("MiB/s", transfer_));
    controls->addSpacing(8);
    controls->addWidget(pause_);
    layout->addWidget(transfer_);
    transfer_->hide();
    connect(limitEnabled_, &QCheckBox::toggled, this, [this](bool enabled) {
        limit_->setEnabled(enabled);
        emit limitChanged(rateLimit());
    });
    connect(limit_, &QDoubleSpinBox::valueChanged, this, [this] { emit limitChanged(rateLimit()); });
    connect(pause_, &QPushButton::toggled, this, [this](bool paused) {
        pause_->setText(paused ? Text::tr("继续") : Text::tr("暂停"));
        speed_->setText(paused ? Text::tr("已暂停") : Text::tr("正在计算速度…"));
        updateSummary();
        emit pauseRequested(paused);
    });

    connect(cancel_, &QPushButton::clicked, this, &TaskPanel::cancelRequested);
}

LogPanel::LogPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("logPanel");
    setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 10, 14, 14);
    layout->setSpacing(6);
    auto* header = new QHBoxLayout;
    layout->addLayout(header);
    taskButton_ = new QPushButton(Text::tr("任务日志"), this);
    launchButton_ = new QPushButton(Text::tr("启动日志"), this);
    auto* collapse = new QPushButton(Text::tr("收起"), this);
    collapse->setAccessibleName(Text::tr("收起日志"));
    for (auto* button : {taskButton_, launchButton_, collapse}) {
        button->setFlat(true);
        button->setCheckable(button != collapse);
        button->setCursor(Qt::PointingHandCursor);
        if (button == collapse) header->addStretch();
        header->addWidget(button);
    }
    logs_ = new QStackedWidget(this);
    logs_->setObjectName("logViews");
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
        log_->setPlainText(displayText(QString::fromUtf8(history.readAll()).trimmed()));
        log_->moveCursor(QTextCursor::End);
    }
    log_->setPlaceholderText(Text::tr("暂无任务日志。下载、校验等任务的记录会显示在这里。"));
    launchLog_ = new QPlainTextEdit(logs_);
    launchLog_->setObjectName("launchLog");
    launchLog_->setMaximumBlockCount(5000);
    launchLog_->setPlaceholderText(Text::tr("暂无启动日志。启动游戏后，运行记录会显示在这里。"));
    for (auto* view : {log_, launchLog_}) {
        view->setReadOnly(true);
        view->setLineWrapMode(QPlainTextEdit::NoWrap);
        view->setMinimumSize(0, 0);
        logs_->addWidget(view);
    }
    selectLog(log_);
    hide();
    connect(taskButton_, &QPushButton::clicked, this, [this] { selectLog(log_); });
    connect(launchButton_, &QPushButton::clicked, this, [this] { selectLog(launchLog_); });
    connect(collapse, &QPushButton::clicked, this, &LogPanel::collapseRequested);
}

void LogPanel::selectLog(QPlainTextEdit* view) {
    taskButton_->setChecked(view == log_);
    launchButton_->setChecked(view == launchLog_);
    logs_->setCurrentWidget(view);
    if (view == launchLog_) emit launchLogRequested();
}

bool LogPanel::launchLogOpen() const { return !isHidden() && launchButton_->isChecked(); }

void LogPanel::setLaunchLog(const QString& text) {
    launchLog_->setPlainText(displayText(text));
    launchLog_->moveCursor(QTextCursor::End);
}

void LogPanel::appendLaunchLog(const QString& line) {
    appendEntry(launchLog_, line);
}

void LogPanel::appendLog(const QString& entry) {
    appendEntry(log_, entry);
}

void TaskPanel::begin(const QString& title, bool indeterminate) {
    title_->setText(title);
    appendLog("—— " + title + " ——");
    status_->setToolTip({});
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
    updateSummary();
}

void TaskPanel::setProgress(int percent) {
    const int value = qBound(0, percent, 100);
    if (progress_->maximum() != 0 && value == progress_->value()) return;
    if (progress_->maximum() == 0) progress_->setRange(0, 100);
    progress_->setValue(value);
    updateSummary();
}

void TaskPanel::setStatus(const QString& text, bool error) {
    const auto summary = text.simplified();
    status_->setText(status_->fontMetrics().elidedText(summary, Qt::ElideMiddle, 520));
    status_->setToolTip(summary.left(512));
    Theme::tone(status_, error ? "bad" : "quiet");
    updateSummary();
}

void TaskPanel::updateSummary() {
    const bool error = status_->property("tone") == "bad";
    QString indicator;
    if (error) indicator = "!";
    else if (!progress_->isHidden()) {
        if (pause_->isChecked()) indicator = "Ⅱ";
        else if (!progress_->maximum()) indicator = "…";
        else indicator = QString::number(progress_->value()) + "%";
    }
    emit summaryChanged(indicator, title_->text() + " · " + status_->text(), error);
}

void TaskPanel::appendLog(const QString& line) {
    static const QRegularExpression credentials(R"((\w+://)[^/\s@]+@)");
    static const QRegularExpression query(R"((https?://[^\s?]+)\?\S+)");
    QString safe = line;
    safe.replace(credentials, "\\1***@").replace(query, "\\1?…");
    const QString entry = QString("[%1] %2").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"), safe);
    emit logMessage(entry);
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

qint64 TaskPanel::rateLimit() const {
    return limitEnabled_->isChecked() ? qRound64(limit_->value() * MiB) : 0;
}

void TaskPanel::showTransfer(bool visible) {
    transfer_->setVisible(visible);
    pause_->setChecked(false);
    speed_->setText(Text::tr("正在计算速度…"));
}

void TaskPanel::transferStats(qint64 rate, qint64 seconds, bool paused) {
    if (paused || pause_->isChecked()) return;
    QString eta = seconds < 0 ? Text::tr("估算中") : QString("%1:%2:%3")
        .arg(seconds / 3600).arg(seconds / 60 % 60, 2, 10, QChar('0')).arg(seconds % 60, 2, 10, QChar('0'));
    const auto speed = QLocale().toString(double(rate) / MiB, 'f', 2) + " MiB/s";
    speed_->setText(speed + "\n" + Text::tr("预计剩余 %1").arg(eta));
}

void TaskPanel::finish() {
    showTransfer(false);
    progress_->setVisible(false);
    cancel_->setVisible(false);
    cancel_->setEnabled(false);
    updateSummary();
}

void TaskPanel::setCancelEnabled(bool enabled) { cancel_->setEnabled(enabled); }

}  // namespace quaybolt
