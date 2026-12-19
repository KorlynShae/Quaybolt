#include "Language.h"
#include "UpdateTransaction.h"
#include "Paths.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace quaybolt {
namespace {
constexpr int dirFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
constexpr char pending[] = ".quaybolt-pending";
constexpr char committed[] = ".quaybolt-committed";

QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

struct Directory {
    int fd;
    explicit Directory(const QString& root) : fd(::open(QFile::encodeName(root).constData(), dirFlags)) {}
    Directory(const Directory&) = delete;
    ~Directory() { if (fd >= 0) ::close(fd); }
    bool descend(const QString& component) {
        if (component.isEmpty() || component == "." || component == "..") return false;
        int next = ::openat(fd, QFile::encodeName(component).constData(), dirFlags);
        if (next < 0) return false;
        ::close(fd);
        fd = next;
        return true;
    }
};

// 空串表示不存在，其他类型（包括符号链接）和读错误均拒绝处理。
QString identity(int fd, const QByteArray& name) {
    struct stat st{};
    if (::fstatat(fd, name.constData(), &st, AT_SYMLINK_NOFOLLOW))
        return errno == ENOENT ? QString() : QString("!");
    if (!S_ISREG(st.st_mode)) return "!";
    return QString::number(st.st_dev) + "-" + QString::number(st.st_ino);
}

struct Target : Directory {
    QByteArray name, part, backup;
    explicit Target(const QString& root) : Directory(root) {}
    bool open(const QString& path, const QString& staged) {
        auto components = path.split('/');
        name = QFile::encodeName(components.takeLast());
        if (fd < 0 || path.contains(QChar::Null) || name.isEmpty() || name == "." || name == ".." ||
            name.startsWith(".quaybolt-")) return false;
        for (const auto& dir : components) if (!descend(dir)) return false;
        part = QFile::encodeName(staged);
        backup = ".quaybolt-" + digest(path.toUtf8()) + ".bak";
        return part.isEmpty() || (part.startsWith(".quaybolt-") && part.endsWith(".part") &&
                                  !part.contains('/') && !part.contains('\0'));
    }
    bool verify(const UpdateEntry& entry, const std::atomic_bool& cancel) const {
        QFile file;
        const int input = ::openat(fd, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (input < 0) return false;
        if (!file.open(input, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
            ::close(input);
            return false;
        }
        if (file.size() != entry.size) return false;
        QCryptographicHash hash(QCryptographicHash::Md5);
        QByteArray data(256 * 1024, Qt::Uninitialized);
        for (qint64 left = entry.size; left > 0;) {
            if (cancel.load()) return false;
            auto n = file.read(data.data(), std::min<qint64>(data.size(), left));
            if (n <= 0) return false;
            hash.addData(QByteArrayView(data.constData(), n));
            left -= n;
        }
        return !cancel.load() && (entry.md5.isEmpty() ? !entry.size : hash.result().toHex() == entry.md5.toLatin1());
    }
    bool restore(const QString& old, const QString& fresh, bool done) {
        const auto saved = identity(fd, backup);
        if (!saved.isEmpty() && saved != old) return false;
        if (!done) {
            auto current = identity(fd, name);
            if (!fresh.isEmpty() && current == fresh) {
                if (!identity(fd, part).isEmpty() ||
                    ::renameat2(fd, name.constData(), fd, part.constData(), RENAME_NOREPLACE)) return false;
                current.clear();
            }
            if (current.isEmpty() && !old.isEmpty() && saved == old)
                return !::renameat2(fd, backup.constData(), fd, name.constData(), RENAME_NOREPLACE) && !::fsync(fd);
            if (current != old) return false;
        }
        return saved.isEmpty() ? !::fsync(fd) : !::unlinkat(fd, backup.constData(), 0) && !::fsync(fd);
    }
};

bool save(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() ||
        !file.flush() || ::fsync(file.handle()) || !file.commit()) return false;
    Directory dir(QFileInfo(path).absolutePath());
    return dir.fd >= 0 && !::fsync(dir.fd);
}
}

QString updateStatePath(const QString& root) {
    struct stat st{};
    if (::stat(QFile::encodeName(root).constData(), &st)) return {};
    return paths::manifestsDir() + "/" + digest(root.toUtf8() + ':' + QByteArray::number(st.st_ino));
}

bool hasPendingUpdate(const QString& root) {
    const QDir dir(root);
    return dir.exists(pending) || dir.exists(committed);
}

bool recoverUpdate(const QString& root, bool readOnly, QString* error) {
    Directory dir(root);
    if (dir.fd < 0) {
        if (error) *error = Text::tr("无法打开更新目录");
        return false;
    }
    const auto active = identity(dir.fd, pending);
    const auto complete = identity(dir.fd, committed);
    if (active.isEmpty() && complete.isEmpty()) return true;
    auto fail = [&] {
        if (error) *error = readOnly ? Text::tr("检测到未结束的更新，请先运行下载 / 修复以恢复")
                                    : Text::tr("无法安全恢复更新，请保留断点、备份和原启动器数据目录：") + root;
        return false;
    };
    if (readOnly || active == "!" || complete == "!" || (!active.isEmpty() && !complete.isEmpty())) return fail();
    const bool done = !complete.isEmpty();
    const auto marker = done ? committed : pending;
    // 安装目录只保存摘要。恢复路径从启动器自己的日志读取，拒绝外部伪造的操作列表。
    const auto state = updateStatePath(root);
    if (state.isEmpty()) return fail();
    QFile file(state + "/transaction.json");
    QFile stamp(root + "/" + marker);
    if (!file.open(QIODevice::ReadOnly) || !stamp.open(QIODevice::ReadOnly)) return fail();
    const auto bytes = file.readAll();
    if (digest(bytes) != stamp.read(65)) return fail();
    const auto rows = QJsonDocument::fromJson(bytes).array();
    if (rows.isEmpty()) return fail();
    for (qsizetype i = rows.size(); i > 0; --i) {
        auto row = rows[i - 1].toArray();
        Target t(root);
        if (row.size() != 4 || !t.open(row[0].toString(), row[1].toString()) ||
            !t.restore(row[2].toString(), row[3].toString(), done)) return fail();
    }
    if (::unlinkat(dir.fd, marker, 0) || ::fsync(dir.fd)) return fail();
    file.remove();
    return true;
}

bool publishUpdate(const QString& root, const QVector<UpdateEntry>& entries,
                   const std::atomic_bool& cancel, QString& error,
                   const std::function<void(int, int)>& progress, bool* recoveryFailed) {
    if (recoveryFailed) *recoveryFailed = false;
    if (entries.isEmpty()) return !cancel.load();
    Directory dir(root);
    QJsonArray rows;
    for (const auto& e : entries) {
        Target t(root);
        error = Text::tr("无法准备更新：") + e.path;
        if (cancel.load() || !t.open(e.path, e.part) || !identity(t.fd, t.backup).isEmpty()) return false;
        const QString old = identity(t.fd, t.name);
        const QString fresh = e.part.isEmpty() ? QString() : identity(t.fd, t.part);
        if (old == "!" || fresh == "!" || (e.part.isEmpty() ? old.isEmpty() : fresh.isEmpty())) return false;
        rows.append(QJsonArray{e.path, e.part, old, fresh});
    }
    const auto data = QJsonDocument(rows).toJson(QJsonDocument::Compact);
    const auto state = updateStatePath(root);
    error = Text::tr("无法持久化更新记录，请检查可用空间和权限");
    if (state.isEmpty() || !QDir().mkpath(state) || !save(state + "/transaction.json", data) ||
        !save(root + "/" + pending, digest(data))) return false;

    // 先保留原件再安装新件。每一步均可由 inode 判断是否执行过，恢复过程中再次退出也可重试。
    bool ok = true;
    for (int i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        const auto row = rows[i].toArray();
        Target t(root);
        error = Text::tr("更新替换或最终校验失败：") + e.path;
        if (cancel.load() || !t.open(e.path, e.part) ||
            identity(t.fd, t.name) != row[2].toString() ||
            (e.part.isEmpty() ? !t.verify(e, cancel) : identity(t.fd, t.part) != row[3].toString()) ||
            (!row[2].toString().isEmpty() &&
             (::renameat2(t.fd, t.name.constData(), t.fd, t.backup.constData(), RENAME_NOREPLACE) || ::fsync(t.fd))) ||
            (!e.part.isEmpty() &&
             (::renameat2(t.fd, t.part.constData(), t.fd, t.name.constData(), RENAME_NOREPLACE) ||
              ::fsync(t.fd) || !t.verify(e, cancel)))) {
            ok = false;
            break;
        }
        progress(i + 1, entries.size());
    }
    if (ok && !cancel.load() && !::renameat2(dir.fd, pending, dir.fd, committed, RENAME_NOREPLACE)) {
        error.clear();
        if (::fsync(dir.fd) || !recoverUpdate(root, false, &error)) {
            error = Text::tr("更新已提交，备份清理将在下次运行时重试");
        }
        return true;
    }
    QString recovery;
    if (!recoverUpdate(root, false, &recovery)) {
        if (recoveryFailed) *recoveryFailed = true;
        error += "，" + recovery;
    } else error += Text::tr("，已回滚");
    return false;
}
}
