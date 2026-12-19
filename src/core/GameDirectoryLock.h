#pragma once

#include "Language.h"
#include <QFile>
#include <QDir>
#include "UpdateTransaction.h"
#include <QString>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace quaybolt {

// Linux 目录锁不创建文件。别名路径指向同一目录时，GUI 和 CLI 也会互斥。
class GameDirectoryLock {
public:
    enum class Mode { Read, Exclusive, Uninstall };
    GameDirectoryLock() = default;
    GameDirectoryLock(const GameDirectoryLock&) = delete;
    GameDirectoryLock& operator=(const GameDirectoryLock&) = delete;
    ~GameDirectoryLock() { release(); }

    bool acquire(const QString& path, Mode mode, QString* error) {
        release();
        fd_ = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        const int op = mode == Mode::Read ? LOCK_SH : LOCK_EX;
        if (fd_ >= 0 && ::flock(fd_, op | LOCK_NB) == 0) {
            // 卸载确认期间独占目录，但不自动恢复或改写未完成的更新。
            if (recoverUpdate(QDir(path).canonicalPath(), mode != Mode::Exclusive, error)) return true;
            release();
            return false;
        }
        const int code = errno;
        release();
        if (error) {
            *error = code == EWOULDBLOCK
                ? Text::tr("游戏目录正由其他栈跃任务使用：") + path
                : Text::tr("无法锁定游戏目录：") + path + "（" + QString::fromLocal8Bit(std::strerror(code)) + "）";
        }
        return false;
    }

    bool matchesDirectory(const QString& path) const {
        struct stat locked{}, current{};
        return fd_ >= 0 && ::fstat(fd_, &locked) == 0 &&
               ::lstat(QFile::encodeName(path).constData(), &current) == 0 &&
               locked.st_dev == current.st_dev && locked.st_ino == current.st_ino;
    }

    void release() {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }

private:
    int fd_ = -1;
};

}  // namespace quaybolt
