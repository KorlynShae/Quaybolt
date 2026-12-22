#include "Language.h"
#include "GameProcess.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QProcessEnvironment>

#include <csignal>
#include <unistd.h>

#include "Paths.h"

namespace quaybolt {

namespace {

// 超时可通过环境变量覆盖，便于自动化测试。
int startupTimeoutMs() {
    bool ok = false;
    const int value = qEnvironmentVariableIntValue("QUAYBOLT_STARTUP_TIMEOUT_MS", &ok);
    return ok && value > 0 ? value : 180'000;
}

// 仅检查本次 UMU/Gamescope 启动树。命令行参数中出现游戏路径不代表游戏已启动。
bool gameProcessPresent(qint64 pid, const QString& gameName) {
    if (pid <= 0 || gameName.isEmpty()) return false;
    QList<qint64> pending{pid};
    QSet<qint64> seen;
    while (!pending.isEmpty()) {
        const auto current = pending.takeLast();
        if (seen.contains(current)) continue;
        seen.insert(current);
        const QString path = "/proc/" + QString::number(current);
        QFile comm(path + "/comm");
        if (comm.open(QIODevice::ReadOnly) &&
            QString::fromUtf8(comm.readAll()).trimmed().compare(gameName.left(15), Qt::CaseInsensitive) == 0)
            return true;
        QFile cmdline(path + "/cmdline");
        if (cmdline.open(QIODevice::ReadOnly)) {
            const auto first = QString::fromUtf8(cmdline.read(4096).split('\0').first()).replace('\\', '/');
            if (first.section('/', -1).compare(gameName, Qt::CaseInsensitive) == 0) return true;
        }
        const QDir tasks(path + "/task");
        for (const QString& tid : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            QFile children(tasks.filePath(tid + "/children"));
            if (!children.open(QIODevice::ReadOnly)) continue;
            for (const auto& item : children.readAll().split(' ')) {
                const auto child = item.toLongLong();
                if (child > 0) pending.append(child);
            }
        }
    }
    return false;
}

constexpr int kKillGraceMs = 10'000;        // SIGTERM 到 SIGKILL 的宽限
}  // namespace

GameProcess::GameProcess(QObject* parent) : QObject(parent) {
    process_.setProcessChannelMode(QProcess::MergedChannels);

    startupTimer_.setSingleShot(true);
    startupTimer_.setInterval(startupTimeoutMs());
    connect(&startupTimer_, &QTimer::timeout, this, [this] {
        if (state_ != State::Starting) return;
        timedOut_ = true;
        stopRequested_ = true;
        summary_ = Text::tr("启动超时：%1 秒内未确认游戏运行").arg(startupTimeoutMs() / 1000);
        writeLog("[quaybolt] " + summary_);
        setState(State::Stopping);
        killGroup(SIGTERM);
        killTimer_.start(kKillGraceMs);
    });

    runningTimer_.setInterval(500);
    connect(&runningTimer_, &QTimer::timeout, this, [this] {
        if (state_ != State::Starting || !gameProcessPresent(process_.processId(), gameName_)) return;
        runningTimer_.stop();
        startupTimer_.stop();
        summary_ = Text::tr("已检测到游戏进程：") + gameName_;
        writeLog("[quaybolt] " + summary_);
        setState(State::Running);
    });

    killTimer_.setSingleShot(true);
    killTimer_.setInterval(kKillGraceMs);
    connect(&killTimer_, &QTimer::timeout, this, [this] {
        if (process_.state() != QProcess::Running) return;
        if (!stopRequested_ && !timedOut_) return;
        writeLog(Text::tr("[quaybolt] 停止超时，强制结束进程组。"));
        killGroup(SIGKILL);
    });

    connect(&process_, &QProcess::readyRead, this, &GameProcess::handleReadyRead);
    connect(&process_, &QProcess::finished, this, &GameProcess::handleFinished);
    connect(&process_, &QProcess::errorOccurred, this, &GameProcess::handleError);
    connect(&process_, &QProcess::started, this, [this] {
        runningTimer_.start();
        startupTimer_.start();
    });
}

GameProcess::~GameProcess() {
    // 直接销毁窗口时，等待子进程退出不能再回调已开始析构的界面。
    disconnect(&process_, nullptr, this, nullptr);
    if (process_.state() != QProcess::NotRunning) {
        killGroup(SIGKILL);
        process_.kill();
        process_.waitForFinished(2000);
    }
}

QString GameProcess::stateText(State state) {
    switch (state) {
        case State::Idle: return Text::tr("未启动");
        case State::Starting: return Text::tr("启动中");
        case State::Running: return Text::tr("已运行");
        case State::Stopping: return Text::tr("停止中");
        case State::Stopped: return Text::tr("已退出");
        case State::Failed: return Text::tr("启动失败");
    }
    return {};
}

bool GameProcess::waitForFinished(int timeoutMs) {
    if (process_.state() == QProcess::NotRunning) return true;
    return process_.waitForFinished(timeoutMs);
}

void GameProcess::finishOnce(State state, int exitCode, const QString& summary) {
    if (finishedEmitted_) return;
    directoryLock_.release();
    finishedEmitted_ = true;
    emit finished(state, exitCode, summary);
}

void GameProcess::setState(State state) {
    if (state_ == state) return;
    state_ = state;
    emit stateChanged(state);
}

void GameProcess::writeLog(const QString& line) {
    if (log_.isOpen()) {
        log_.write(line.toUtf8() + '\n');
        log_.flush();
    }
    emit logWritten(line);
}

bool GameProcess::start(LaunchPlan plan, const QString& logPath, QString* error) {
    if (isActive()) {
        if (error != nullptr) *error = Text::tr("该游戏已在启动或运行中");
        return false;
    }
    if (plan.program.isEmpty()) {
        if (error != nullptr) *error = Text::tr("启动计划缺少可执行程序");
        return false;
    }

    log_.close();
    logPath_ = logPath;
    if (!logPath_.isEmpty()) {
        if (paths::ensureDir(QFileInfo(logPath_).absolutePath()).isEmpty()) {
            if (error != nullptr) *error = Text::tr("无法创建日志目录");
            return false;
        }
        log_.setFileName(logPath_);
        if (!log_.open(QIODevice::WriteOnly | QIODevice::Append)) {
            if (error != nullptr) *error = Text::tr("无法写入日志：") + log_.errorString();
            return false;
        }
    }

    if (!directoryLock_.acquire(plan.workingDirectory, GameDirectoryLock::Mode::Exclusive, error)) {
        log_.close();
        return false;
    }
    gameName_ = QFileInfo(plan.gameExecutable).fileName();
    buffer_.clear();
    summary_.clear();
    stopRequested_ = false;
    timedOut_ = false;
    finishedEmitted_ = false;

    for (const QString& path : plan.managedCacheDirs) {
        if (!paths::ensureDir(path).isEmpty() && QFileInfo(path).isWritable()) continue;
        for (const auto& key : plan.managedCacheKeys) plan.setEnv.remove(key);
        plan.notes << Text::tr("着色器缓存目录不可用，已回退到系统默认设置：") + path;
        break;
    }
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const auto& name : plan.unsetEnv) environment.remove(name);
    for (auto it = plan.setEnv.cbegin(); it != plan.setEnv.cend(); ++it) environment.insert(it.key(), it.value());

    process_.setProcessEnvironment(environment);
    process_.setWorkingDirectory(plan.workingDirectory);
    process_.setProgram(plan.program);
    process_.setArguments(plan.args);
#if defined(Q_OS_UNIX)
    // 独立进程组：停止时只影响本次启动拉起的整条链。
    process_.setChildProcessModifier([] { setpgid(0, 0); });
#endif

    writeLog(Text::tr("[quaybolt] 启动时间：") + QDateTime::currentDateTime().toString(Qt::ISODate));
    writeLog("[quaybolt] " + describePlan(plan).trimmed());
    writeLog(Text::tr("[quaybolt] 命令：%1 %2").arg(plan.program, plan.args.join(' ')));

    setState(State::Starting);
    process_.start();
    if (!process_.waitForStarted(10'000)) {
        const QString message = Text::tr("无法启动进程：") + process_.errorString();
        summary_ = message;
        writeLog("[quaybolt] " + message);
        setState(State::Failed);
        if (error != nullptr) *error = message;
        finishOnce(State::Failed, -1, message);
        return false;
    }
    return true;
}

void GameProcess::stop() {
    if (!isActive() || stopRequested_) return;
    stopRequested_ = true;
    summary_ = Text::tr("正在停止游戏");
    setState(State::Stopping);
    writeLog(Text::tr("[quaybolt] 收到停止请求，正在停止游戏进程组。"));
    killGroup(SIGTERM);
    killTimer_.start();
}

void GameProcess::killGroup(int signal) {
    const qint64 pid = process_.processId();
    if (pid <= 0) return;
    if (::kill(-static_cast<pid_t>(pid), signal) != 0) {
        // 进程组可能尚未建立或已退出，退回单进程信号。
        ::kill(static_cast<pid_t>(pid), signal);
    }
}

void GameProcess::handleReadyRead() {
    buffer_ += process_.readAll();
    int newline = buffer_.indexOf('\n');
    while (newline >= 0) {
        const QByteArray line = buffer_.left(newline);
        buffer_.remove(0, newline + 1);
        const QString text = QString::fromUtf8(line).trimmed();
        if (!text.isEmpty()) {
            writeLog(text);
            emit logLine(text);
        }
        newline = buffer_.indexOf('\n');
    }
}

void GameProcess::handleFinished(int exitCode, QProcess::ExitStatus status) {
    startupTimer_.stop();
    runningTimer_.stop();
    killTimer_.stop();

    if (!buffer_.isEmpty()) {
        writeLog(QString::fromUtf8(buffer_).trimmed());
        emit logLine(QString::fromUtf8(buffer_).trimmed());
        buffer_.clear();
    }

    if (timedOut_) {
        // 超时后 umu-run 会以 241 收尾，不能覆盖超时结论。
        setState(State::Failed);
        writeLog("[quaybolt] " + summary_);
        finishOnce(State::Failed, exitCode, summary_);
        return;
    }

    const bool reachedRunning = state_ == State::Running;
    const bool interrupted = status == QProcess::CrashExit;

    if (stopRequested_ && state_ != State::Failed) {
        summary_ = Text::tr("已停止（退出码 %1）").arg(exitCode);
        setState(State::Stopped);
        writeLog("[quaybolt] " + summary_);
        finishOnce(State::Stopped, exitCode, summary_);
        return;
    }

    // 主动停止已在上面处理。未请求停止时保留异常退出原因。
    if (exitCode == 5 && status == QProcess::NormalExit &&
        process_.arguments().contains(process_.workingDirectory() + "/GenshinImpact.exe")) {
        summary_ = Text::tr("原神国际服退出（代码 5），请检查 Proton 日志中的 HoYoProtect 加载结果");
        setState(State::Failed);
        writeLog("[quaybolt] " + summary_);
        finishOnce(State::Failed, exitCode, summary_);
        return;
    }
    if (reachedRunning && !interrupted && exitCode == 0) {
        summary_ = Text::tr("已退出（退出码 0）");
        setState(State::Stopped);
        writeLog("[quaybolt] " + summary_);
        finishOnce(State::Stopped, exitCode, summary_);
        return;
    }

    const QString reason = reachedRunning ? Text::tr("游戏异常退出") : Text::tr("尚未确认游戏进程，启动器已退出");
    summary_ = reason + (interrupted ? Text::tr("（进程被信号终止）") : Text::tr("（退出码 %1）").arg(exitCode));
    setState(State::Failed);
    writeLog("[quaybolt] " + summary_);
    finishOnce(State::Failed, exitCode, summary_);
}

void GameProcess::handleError(QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
        summary_ = Text::tr("无法启动进程：") + process_.errorString();
        setState(State::Failed);
        writeLog("[quaybolt] " + summary_);
        finishOnce(State::Failed, -1, summary_);
    }
}

}  // namespace quaybolt
