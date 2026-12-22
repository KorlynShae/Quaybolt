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
            if (contains(config.winePrefix) || contains(config.legacyPrefix)) return false;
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

namespace {
bool installed(const QString& dir, const QString& executable) {
    if (dir.isEmpty()) return false;
    const QFileInfo file(QDir(dir).filePath(executable));
    return file.isFile() && file.size() > 0;
}

void resolveLibraryPaths(Settings& settings, const QString& oldRoot) {
    for (const auto& game : games()) {
        for (const auto region : {Region::China, Region::Global}) {
            auto& regions = settings.games[game.id].regions;
            if (!regions.contains(regionId(region)))
                regions.insert(regionId(region), settings.regionConfig(game, region));
            auto& config = regions[regionId(region)];
            const auto target = paths::libraryGameDir(settings.libraryRoot, game, region);
            const auto current = QDir::cleanPath(config.installDir);
            if (current == target) continue;
            const auto exe = game.executableFor(region);
            if (installed(current, exe)) continue;
            // 旧版本更换库根目录后可能仍指向最初的默认库。
            const bool wasDefault = current == paths::libraryGameDir(oldRoot, game, region) ||
                current == paths::libraryGameDir(paths::defaultLibraryRoot(), game, region);
            const bool emptyDefault = wasDefault && (!QDir(current).exists() || QDir(current).isEmpty());
            if (config.installDir.isEmpty() || emptyDefault || installed(target, exe))
                config.installDir = target;
        }
    }
}
}  // namespace

void discoverLibraryGames(Settings& settings) {
    if (!settings.recoveryRequired && QDir::isAbsolutePath(settings.libraryRoot))
        resolveLibraryPaths(settings, settings.libraryRoot);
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
    resolveLibraryPaths(updated, settings.libraryRoot);

    for (const auto& game : games()) {
        for (const Region region : {Region::China, Region::Global}) {
            const QString path = paths::libraryGameDir(normalized, game, region);
            if (paths::ensureDir(path, &ensureError).isEmpty()) {
                if (error != nullptr) *error = ensureError;
                return false;
            }
            GameConfig& config = updated.games[game.id];
            RegionConfig& regionConfig = config.regions[regionId(region)];
            if (regionConfig.winePrefix.isEmpty()) {
                regionConfig.winePrefix = paths::defaultPrefix(game.id, region);
            }
        }
    }

    settings = updated;
    return true;
}

}  // namespace quaybolt
