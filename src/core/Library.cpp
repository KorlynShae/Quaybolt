#include "Language.h"
#include "Library.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include "Catalog.h"
#include "GamePatch.h"
#include "Paths.h"

namespace quaybolt {

bool isDedicatedGameDirectory(const Settings& settings, const GameDescriptor& game,
                              Region region, const QString& path) {
    const auto root = QDir(path).canonicalPath();
    if (root.isEmpty() || root == "/" || root != QDir::cleanPath(path) || QFileInfo(QDir::cleanPath(path)).isSymLink())
        return false;
    const auto exe = game.executableFor(region);
    const QFileInfo entry(root + "/" + exe);
    const QFileInfo data(root + "/" + entry.completeBaseName() + "_Data");
    if (!entry.isFile() || entry.isSymLink() || entry.size() == 0 || !data.isDir() || data.isSymLink())
        return false;

    // 禁止移动共享目录、其他安装及启动器依赖。仅比较完整的路径段。
    const auto contains = [&](const QString& other) {
        if (other.isEmpty()) return false;
        auto resolved = QFileInfo(other).canonicalFilePath();
        if (resolved.isEmpty()) resolved = QDir::cleanPath(other);
        return resolved == root || resolved.startsWith(root + '/');
    };
    if (contains(QDir::homePath()) || contains(paths::appDataDir()) || contains(settings.libraryRoot) ||
        contains(paths::cacheDir()) || contains(QCoreApplication::applicationFilePath())) return false;
    for (auto location : {QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation,
                          QStandardPaths::DownloadLocation, QStandardPaths::PicturesLocation,
                          QStandardPaths::MusicLocation, QStandardPaths::MoviesLocation})
        if (contains(QStandardPaths::writableLocation(location))) return false;
    for (const auto& component : {settings.umu, settings.proton}) {
        if (contains(component.path) || contains(component.installRoot)) return false;
        for (const auto& item : component.entries)
            if (contains(item.path)) return false;
    }
    for (const auto& other : games()) {
        for (auto server : {Region::China, Region::Global}) {
            const auto config = settings.regionConfig(other, server);
            if (contains(config.winePrefix)) return false;
            if (other.id == game.id && server == region) continue;
            if (contains(config.installDir)) return false;
            const auto otherExe = other.executableFor(server);
            if (otherExe != exe && QFileInfo::exists(root + "/" + otherExe)) return false;
        }
    }
    return true;
}

bool clearInstallationData(const GameDescriptor& game, Region region,
                           const QString& cache, const QString& index) {
    bool ok = true;
    if (QFileInfo::exists(cache)) {
        ok = QDir(cache).canonicalPath() == QDir::cleanPath(cache) && clearPatchCache(cache);
    }
    if (index.isEmpty()) return false;
    if (!QFileInfo::exists(index)) return ok;
    const QDir dir(index);
    if (dir.canonicalPath() != QDir::cleanPath(index)) return false;
    const auto prefix = officialGameId(game.id, region) + "-";
    auto categories = game.voices;
    categories << "game";
    for (const auto& category : categories) {
        const QFileInfo file(dir.filePath(prefix + category + ".json"));
        if (file.exists() && (!file.isFile() || file.isSymLink() || !QFile::remove(file.filePath())))
            ok = false;
    }
    if (dir.isEmpty()) QDir().rmdir(index);
    return ok;
}

bool prepareLibrary(const QString& root, Settings& settings, QString* error) {
    const QString normalized = paths::normalizeLibraryRoot(root);
    if (normalized.isEmpty()) {
        if (error != nullptr) *error = Text::tr("游戏库目录为空");
        return false;
    }

    QString ensureError;
    if (paths::ensureDir(normalized, &ensureError).isEmpty()) {
        if (error != nullptr) *error = ensureError;
        return false;
    }

    // 先整体检查目标位置，避免建立到一半才失败。
    for (const auto& game : games()) {
        for (const Region region : {Region::China, Region::Global}) {
            const QString path = paths::libraryGameDir(normalized, game, region);
            const QFileInfo info(path);
            if (info.exists() && !info.isDir()) {
                if (error != nullptr) {
                    *error = Text::tr("目标位置被普通文件占用：%1（已保留原文件）").arg(path);
                }
                return false;
            }
        }
    }

    Settings updated = settings;
    updated.libraryRoot = normalized;
    const QString oldRoot = settings.libraryRoot;

    for (const auto& game : games()) {
        for (const Region region : {Region::China, Region::Global}) {
            const QString path = paths::libraryGameDir(normalized, game, region);
            if (paths::ensureDir(path, &ensureError).isEmpty()) {
                if (error != nullptr) *error = ensureError;
                return false;
            }
            GameConfig& config = updated.games[game.id];
            RegionConfig& regionConfig = config.regions[regionId(region)];
            // 只替换空路径或仍指向旧库根目录的默认路径；导入的原路径保持不动。
            const auto oldDefault = paths::libraryGameDir(oldRoot, game, region);
            if (regionConfig.installDir.isEmpty() ||
                (!oldRoot.isEmpty() && oldRoot != normalized &&
                 QDir::cleanPath(regionConfig.installDir) == QDir::cleanPath(oldDefault))) {
                regionConfig.installDir = path;
            }
            if (regionConfig.winePrefix.isEmpty()) {
                regionConfig.winePrefix = paths::defaultPrefix(game.id, region);
            }
        }
    }

    settings = updated;
    return true;
}

}  // namespace quaybolt
