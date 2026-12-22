#pragma once

#include <QFile>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include "Launch.h"
#include "GameDirectoryLock.h"

namespace quaybolt {

// 一次游戏启动的进程管理。同一对象负责一条启动链，不跨游戏复用。
class GameProcess : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Starting, Running, Stopping, Stopped, Failed };

    explicit GameProcess(QObject* parent = nullptr);
    ~GameProcess() override;

    // 启动一条启动链。成功返回 true，失败时通过 error 返回原因（进程未起来）。
    bool start(LaunchPlan plan, const QString& logPath, QString* error);
    // 请求停止：向本次启动的进程组发 SIGTERM，10 秒后升级为 SIGKILL。
    void stop();

    State state() const { return state_; }
    bool isActive() const { return state_ == State::Starting || state_ == State::Running || state_ == State::Stopping; }
    QString workingDirectory() const { return process_.workingDirectory(); }
    QString logPath() const { return logPath_; }
    QString summary() const { return summary_; }

    static QString stateText(State state);

    // 等待进程真正退出（关闭窗口时给优雅退出留时间）。
    bool waitForFinished(int timeoutMs);

signals:
    void stateChanged(quaybolt::GameProcess::State state);
    void logLine(const QString& line);  // 子进程输出，供命令行使用
    void logWritten(const QString& line);  // 含启动参数和进程状态的完整日志
    // 最终状态只会是 Stopped 或 Failed。
    void finished(quaybolt::GameProcess::State finalState, int exitCode, const QString& summary);

private:
    void setState(State state);
    void handleReadyRead();
    void handleFinished(int exitCode, QProcess::ExitStatus status);
    void handleError(QProcess::ProcessError error);
    void killGroup(int signal);
    void writeLog(const QString& line);
    void finishOnce(State state, int exitCode, const QString& summary);

    GameDirectoryLock directoryLock_;
    QString gameName_;
    QProcess process_;
    QFile log_;
    QTimer startupTimer_;
    QTimer runningTimer_;
    QTimer killTimer_;
    QByteArray buffer_;
    QString logPath_;
    QString summary_;
    State state_ = State::Idle;
    bool stopRequested_ = false;
    bool timedOut_ = false;
    bool finishedEmitted_ = false;
};

}  // namespace quaybolt
