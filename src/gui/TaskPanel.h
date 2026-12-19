#pragma once

#include <QWidget>

class QStackedWidget;
class QSpinBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

namespace quaybolt {

// 底部任务区：进度、状态、日志与取消按钮。所有耗时操作都通过它汇总展示。
class TaskPanel : public QWidget {
    Q_OBJECT
public:
    explicit TaskPanel(QWidget* parent = nullptr);

    void begin(const QString& title, bool indeterminate = false);
    void setProgress(int percent);
    void setStatus(const QString& text, bool error = false);
    void appendLog(const QString& line);
    void showLaunchLog();
    bool launchLogOpen() const;
    void setLaunchLog(const QString& text);
    void appendLaunchLog(const QString& line);
    void finish();
    void showTransfer(bool visible);
    void transferStats(qint64 rate, qint64 seconds, bool paused);
    qint64 rateLimit() const;
    void setCancelEnabled(bool enabled);

signals:
    void launchLogRequested();
    void cancelRequested();
    void pauseRequested(bool paused);
    void limitChanged(qint64 bytesPerSecond);

private:
    QWidget* transfer_ = nullptr;
    QPushButton* pause_ = nullptr;
    QSpinBox* limit_ = nullptr;
    QLabel* speed_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* progress_ = nullptr;
    void selectLog(QPlainTextEdit* view);
    QStackedWidget* logs_ = nullptr;
    QPushButton* taskButton_ = nullptr;
    QPushButton* launchButton_ = nullptr;
    QPushButton* collapse_ = nullptr;
    QPlainTextEdit* launchLog_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
};

}  // namespace quaybolt
