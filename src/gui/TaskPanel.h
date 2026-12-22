#pragma once

#include <QWidget>

class QStackedWidget;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

namespace quaybolt {

// 顶栏任务面板：进度、状态与传输控制。所有耗时操作都通过它汇总展示。
class TaskPanel : public QWidget {
    Q_OBJECT
public:
    explicit TaskPanel(QWidget* parent = nullptr);

    void begin(const QString& title, bool indeterminate = false);
    void setProgress(int percent);
    void setStatus(const QString& text, bool error = false);
    void appendLog(const QString& line);
    void finish();
    void showTransfer(bool visible);
    void transferStats(qint64 rate, qint64 seconds, bool paused);
    qint64 rateLimit() const;
    void setCancelEnabled(bool enabled);

signals:
    void summaryChanged(const QString& indicator, const QString& detail, bool error);
    void logMessage(const QString& line);
    void cancelRequested();
    void pauseRequested(bool paused);
    void limitChanged(qint64 bytesPerSecond);

private:
    void updateSummary();
    QWidget* transfer_ = nullptr;
    QPushButton* pause_ = nullptr;
    QCheckBox* limitEnabled_ = nullptr;
    QDoubleSpinBox* limit_ = nullptr;
    QLabel* speed_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_ = nullptr;
};

// 顶栏下方的日志面板只由用户打开，不随任务或启动状态自动切换。
class LogPanel : public QWidget {
    Q_OBJECT
public:
    explicit LogPanel(QWidget* parent);
    void appendLog(const QString& line);
    bool launchLogOpen() const;
    void setLaunchLog(const QString& text);
    void appendLaunchLog(const QString& line);

signals:
    void launchLogRequested();
    void collapseRequested();

private:
    void selectLog(QPlainTextEdit* view);
    QStackedWidget* logs_ = nullptr;
    QPushButton* taskButton_ = nullptr;
    QPushButton* launchButton_ = nullptr;
    QPlainTextEdit* launchLog_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
};

}  // namespace quaybolt
