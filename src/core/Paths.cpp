#include "Language.h"
#include "Paths.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace quaybolt::paths {

QString dataHome() {
    const QString override = qEnvironmentVariable("QUAYBOLT_DATA_HOME");
    if (!override.isEmpty()) return override;

    const QString xdg = qEnvironmentVariable("XDG_DATA_HOME");
    if (!xdg.isEmpty()) return xdg;

    const QString home = QDir::homePath();
    return home + "/.local/share";
}

QString appDataDir() { return dataHome() + "/quaybolt"; }

QString configFile() { return appDataDir() + "/config.json"; }

QString logDir() { return appDataDir() + "/logs"; }

QString defaultLibraryRoot() { return appDataDir() + "/games"; }

QString componentsDir() { return appDataDir() + "/components"; }

QString prefixesDir() { return appDataDir() + "/prefixes"; }

QString manifestsDir() { return appDataDir() + "/manifests"; }

QString downloadsDir() { return appDataDir() + "/downloads"; }

QString cacheDir() {
    const QString xdg = qEnvironmentVariable("XDG_CACHE_HOME");
    if (!xdg.isEmpty()) return xdg + "/quaybolt";
    return QDir::homePath() + "/.cache/quaybolt";
}

QString libraryGameDir(const QString& libraryRoot, const GameDescriptor& game, Region region) {
    return libraryRoot + "/" + game.directoryName + "/" + regionId(region);
}

QString defaultPrefix(const QString& gameId, Region region) {
    const auto* game = findGame(gameId);
    return game ? libraryGameDir(prefixesDir(), *game, region) : QString();
}

QString flatPrefix(const QString& gameId, Region region) {
    return prefixesDir() + "/" + gameId + "_" + regionId(region);
}

QString normalizeLibraryRoot(const QString& selected) {
    if (selected.isEmpty()) return {};
    const QDir dir(selected);
    const QString path = QDir::cleanPath(dir.absolutePath());
    if (QFileInfo(path).fileName() == "games") return path;
    return path + "/games";
}

QString ensureDir(const QString& path, QString* error) {
    if (path.isEmpty()) {
        if (error != nullptr) *error = Text::tr("路径为空");
        return {};
    }
    QDir dir(path);
    if (dir.exists()) return path;
    if (!QDir().mkpath(path)) {
        if (error != nullptr) {
            const QFileInfo info(path);
            *error = info.exists() ? (Text::tr("目标被同名文件占用：") + path) : (Text::tr("目录不可写或无法创建：") + path);
        }
        return {};
    }
    return path;
}

}  // namespace quaybolt::paths
