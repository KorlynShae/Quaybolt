#include "WinePrefix.h"
#include "Language.h"
#include "Paths.h"

#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QTemporaryDir>
#include <filesystem>
#include <unistd.h>

namespace quaybolt {
namespace {
namespace fs = std::filesystem;

bool inUse(const QString& source) {
    // Wine 可能通过 Proton 的 pfx -> . 别名运行。只检查 Wine 服务进程。
    const QDir proc("/proc");
    for (const auto& pid : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!pid.front().isDigit()) continue;
        const auto base = proc.filePath(pid);
        QFile comm(base + "/comm");
        if (!comm.open(QIODevice::ReadOnly) || !comm.readLine().startsWith("wineserver")) continue;
        if (QFileInfo(base).ownerId() != getuid()) continue;
        QFile env(base + "/environ");
        if (!env.open(QIODevice::ReadOnly)) return true;
        for (const auto& entry : env.readAll().split('\0')) {
            if (!entry.startsWith("WINEPREFIX=")) continue;
            const auto path = QDir(QFile::decodeName(entry.mid(11))).canonicalPath();
            if (path == source || path == source + "/pfx") return true;
        }
    }
    return false;
}

bool validPrefix(const fs::path& root) {
    return fs::is_directory(fs::symlink_status(root / "drive_c")) &&
           fs::is_regular_file(fs::symlink_status(root / "user.reg")) &&
           fs::is_regular_file(fs::symlink_status(root / "system.reg"));
}

void copyPrefix(const fs::path& source, const fs::path& stage, const fs::path& target) {
    // 不跟随 dosdevices/z:、用户主目录或 pfx 自引用。内部绝对链接改指新目录。
    for (const auto& item : fs::recursive_directory_iterator(source)) {
        const auto dest = stage / item.path().lexically_relative(source);
        const auto type = item.symlink_status().type();
        if (type == fs::file_type::symlink) {
            auto link = fs::read_symlink(item);
            if (link.is_relative()) {
                const auto resolved = (item.path().parent_path() / link).lexically_normal();
                const auto relative = resolved.lexically_relative(source);
                // 指向前缀外部的相对链接在迁移后深度变化，保留原目标。
                if (!relative.empty() && *relative.begin() == "..") link = resolved;
            } else {
                const auto relative = link.lexically_normal().lexically_relative(source);
                if (!relative.empty() && *relative.begin() != "..") link = target / relative;
            }
            fs::create_symlink(link, dest);
        } else if (type == fs::file_type::directory) {
            fs::create_directory(dest);
        } else if (type == fs::file_type::regular) {
            fs::copy_file(item.path(), dest);
        } else {
            throw fs::filesystem_error("unsupported prefix entry", item.path(),
                                       std::make_error_code(std::errc::not_supported));
        }
    }
}
}  // namespace

QString prepareWinePrefix(const GameDescriptor& game, Region region, const QString& legacy) {
    const auto target = paths::defaultPrefix(game.id, region);
    const auto parent = QFileInfo(target).absolutePath();
    const auto failure = Text::tr("无法准备 Wine 前缀，原数据已保留。");
    const auto busy = Text::tr("Wine 前缀正在使用，请退出相关游戏后重试。");
    if (target.isEmpty() || QFileInfo(paths::prefixesDir()).isSymLink() ||
        QFileInfo(parent).isSymLink() || paths::ensureDir(parent).isEmpty()) return failure + parent;
    QLockFile lock(target + ".migration.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) return lock.error() == QLockFile::LockFailedError ? busy : failure + target;
    try {
        const fs::path dest = QFile::encodeName(target).constData();
        if (fs::is_symlink(fs::symlink_status(dest))) return failure + target;
        if (fs::exists(dest) && !fs::is_directory(dest)) return failure + target;
        const auto pfx = dest / "pfx";
        if (fs::is_symlink(fs::symlink_status(pfx)) && fs::canonical(pfx) != fs::canonical(dest))
            return failure + target;
        if (legacy.isEmpty() || QDir::cleanPath(legacy) == target || validPrefix(dest)) return {};
        const fs::path old = QFile::encodeName(legacy).constData();
        if (!fs::exists(fs::symlink_status(old))) return {};
        if (!old.is_absolute() || !fs::is_directory(old)) return failure + legacy;
        const auto source = fs::canonical(old);
        const auto canonicalDest = fs::weakly_canonical(dest);
        if (source == canonicalDest || fs::is_empty(source)) return {};
        const auto alias = source / "pfx";
        if (fs::is_symlink(fs::symlink_status(alias)) && fs::canonical(alias) != source)
            return failure + legacy;
        const auto relative = canonicalDest.lexically_relative(source);
        if (relative.empty() || *relative.begin() != ".." || !validPrefix(source) ||
            (fs::exists(dest) && !fs::is_empty(dest))) return failure + legacy;
        const auto path = QFile::decodeName(source.c_str());
        if (inUse(path)) return busy;
        QTemporaryDir temp(parent + "/.migrate-XXXXXX");
        if (!temp.isValid()) return failure + parent;
        const fs::path stage = QFile::encodeName(temp.path()).constData();
        copyPrefix(source, stage, canonicalDest);
        if (inUse(path)) return busy;
        if (!validPrefix(stage)) return failure + legacy;
        // 同一文件系统内一次切换。rename 不会覆盖已有内容的目录。
        fs::rename(stage, dest);
        temp.setAutoRemove(false);
        return {};
    } catch (const fs::filesystem_error& ex) {
        return failure + QString::fromLocal8Bit(ex.what());
    }
}
}  // namespace quaybolt
