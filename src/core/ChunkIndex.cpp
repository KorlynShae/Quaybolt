#include "ChunkIndex.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

namespace quaybolt {
namespace {
bool regular(const QString& root, const QString& path) {
    if (path.contains(QChar::Null)) return false;
    QString full = root;
    for (const auto& part : path.split('/')) {
        if (part.isEmpty() || part == "." || part == ".." || part.startsWith(".quaybolt-")) return false;
        full += "/" + part;
        if (QFileInfo(full).isSymLink()) return false;
    }
    return QFileInfo(full).isFile();
}

QString hashAt(const QString& path, qint64 offset, qint64 len, const std::atomic_bool& cancel) {
    QFile file;
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return {};
    if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return {};
    }
    if (!file.seek(offset)) return {};
    QCryptographicHash hash(QCryptographicHash::Md5);
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    while (len > 0) {
        if (cancel.load()) return {};
        auto n = file.read(buffer.data(), std::min<qint64>(len, buffer.size()));
        if (n <= 0) return {};
        hash.addData(QByteArrayView(buffer.constData(), n));
        len -= n;
    }
    return QString::fromLatin1(hash.result().toHex());
}
}

ChunkIndex::ChunkIndex(QString root) : root_(std::move(root)), state_(updateStatePath(root_)) {}

void ChunkIndex::load(const QString& category, const QSet<QString>& targets,
                      const std::atomic_bool& cancel) {
    if (state_.isEmpty()) return;
    QFile file(state_ + "/" + category + ".json");
    if (!file.open(QIODevice::ReadOnly)) return;
    const auto rows = QJsonDocument::fromJson(file.readAll()).array();
    for (const auto& value : rows) {
        if (cancel.load()) return;
        const auto row = value.toArray();
        if (row.size() != 4) continue;
        const auto path = row[0].toString();
        const auto size = row[1].toInteger(-1);
        const auto md5 = row[2].toString();
        if (size < 0 || md5.size() != 32 || !regular(root_, path)) continue;
        const QString full = root_ + "/" + path;
        if (!targets.contains(path) && QFileInfo(full).size() == size &&
            hashAt(full, 0, size, cancel) == md5)
            obsolete.append({path, {}, md5, size});
        qint64 offset = 0;
        for (const auto& item : row[3].toArray()) {
            const auto pair = item.toArray();
            if (pair.size() != 2) break;
            const auto len = pair[0].toInteger();
            if (len <= 0 || len > size - offset) break;
            if (pair[1].toString().size() == 32)
                chunks_.insert(pair[1].toString(), {path, offset});
            offset += len;
        }
    }
}

void ChunkIndex::add(const QString& category, const SophonAsset& asset, bool changed,
                     const std::atomic_bool& cancel) {
    QJsonArray blocks;
    const auto full = root_ + "/" + asset.path;
    const auto localSize = changed ? QFileInfo(full).size() : asset.size;
    for (const auto& chunk : asset.chunks) {
        if (cancel.load()) return;
        blocks.append(QJsonArray{chunk.sizeDecompressed, chunk.md5Decompressed});
        if (chunk.sizeDecompressed > localSize - chunk.offset) continue;
        // 没有旧版清单的导入目录仍可用当前边界寻找重排的块。
        const auto hash = changed ? hashAt(full, chunk.offset, chunk.sizeDecompressed, cancel)
                                  : chunk.md5Decompressed;
        if (hash.size() == 32) chunks_.insert(hash, {asset.path, chunk.offset});
    }
    manifests_[category].append(QJsonArray{asset.path, asset.size, asset.md5, blocks});
}

ChunkSource ChunkIndex::find(const SophonChunk& chunk, const QString& target,
                             const std::atomic_bool& cancel) const {
    if (chunk.md5Decompressed.isEmpty()) return {};
    const auto range = chunks_.equal_range(chunk.md5Decompressed);
    for (auto i = range.first; i != range.second && !cancel.load(); ++i) {
        const auto& source = i.value();
        if (source.path == target && source.offset == chunk.offset) continue;
        if (hashAt(root_ + "/" + source.path, source.offset, chunk.sizeDecompressed, cancel) ==
            chunk.md5Decompressed) return source;
    }
    return {};
}

bool ChunkIndex::save() const {
    if (state_.isEmpty() || !QDir().mkpath(state_)) return false;
    for (auto i = manifests_.cbegin(); i != manifests_.cend(); ++i) {
        QSaveFile file(state_ + "/" + i.key() + ".json");
        const auto data = QJsonDocument(i.value()).toJson(QJsonDocument::Compact);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) return false;
    }
    return true;
}
}
