#include "Language.h"
#include "ComponentRegistry.h"
#include <algorithm>

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QUuid>

namespace quaybolt {
namespace {

QString newId() { return "@" + QUuid::createUuid().toString(QUuid::WithoutBraces); }

QString normalized(const QString& path) {
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QString entryAt(const ComponentConfig& config, const QString& path) {
    const auto key = normalized(path);
    for (const auto& entry : config.entries)
        if (normalized(entry.path) == key) return entry.id;
    return {};
}

QString directory(ComponentKind kind, const QString& path) {
    return kind == ComponentKind::Umu ? QFileInfo(path).absolutePath() : QDir(path).absolutePath();
}

const QString marker = "/.quaybolt-component";

} // namespace

ComponentConfig& componentConfig(Settings& settings, ComponentKind kind) {
    return kind == ComponentKind::Umu ? settings.umu : settings.proton;
}

QString entryLabel(ComponentKind kind, const ComponentEntry& entry) {
    ComponentConfig info;
    info.path = entry.path;
    info.version = entry.version;
    return componentVersionLabel(kind, info);
}

bool selectComponent(ComponentConfig& config, const QString& id) {
    for (const auto& entry : config.entries) {
        if (entry.id != id) continue;
        config.currentId = id;
        config.path = entry.path;
        config.version = entry.version;
        return true;
    }
    return false;
}

QString componentSelection(const ComponentConfig& config, ComponentKind kind, const QString& overrideId) {
    if (overrideId.isEmpty()) return config.path;
    for (const auto& entry : config.entries)
        if (entry.id == overrideId) return entry.path;
    if (overrideId.startsWith('@') || overrideId.contains('/') || overrideId == ".." || overrideId == ".") return {};
    return componentPath(kind, config.installRoot, overrideId);
}

void migrateComponents(Settings& settings) {
    for (auto kind : {ComponentKind::Umu, ComponentKind::Proton}) {
        auto& config = componentConfig(settings, kind);
        if (config.indexed) continue;
        config.indexed = true;
        detectComponent(kind, config);
        // 旧配置没有记录文件归属，扫描到的目录只引用，不能由启动器删除。
        if (!config.path.isEmpty()) {
            config.currentId = newId();
            config.entries.append({config.currentId, config.path, config.version, false});
        }
        for (const auto& version : installedVersions(kind, config.installRoot)) {
            const auto path = componentPath(kind, config.installRoot, version);
            if (entryAt(config, path).isEmpty()) config.entries.append({newId(), path, version, false});
        }
        for (auto& game : settings.games) {
            auto& value = kind == ComponentKind::Umu ? game.umuVersion : game.protonVersion;
            if (value.isEmpty() || value.startsWith('@')) continue;
            const auto id = entryAt(config, componentPath(kind, config.installRoot, value));
            if (!id.isEmpty()) value = id;
        }
    }
}

bool addExternal(ComponentConfig& config, ComponentKind kind, const QString& path,
                 const QString& replaceId, QString& error) {
    if (!QDir::isAbsolutePath(path) || !componentAvailable(kind, path)) {
        error = kind == ComponentKind::Umu ? Text::tr("请选择可执行的 umu-run 文件") : Text::tr("请选择包含可执行 proton 文件的版本目录");
        return false;
    }
    const auto existing = entryAt(config, path);
    if (!existing.isEmpty() && existing != replaceId) {
        error = Text::tr("这个组件已在列表中");
        return false;
    }
    error.clear();
    const auto id = replaceId.isEmpty() ? newId() : replaceId;
    if (replaceId.isEmpty()) config.entries.append({id, path, {}, false});
    else {
        auto it = std::find_if(config.entries.begin(), config.entries.end(),
                               [&](const auto& item) { return item.id == id; });
        if (it == config.entries.end() || componentAvailable(kind, it->path)) {
            error = Text::tr("仅失效的组件可以重新定位");
            return false;
        }
        *it = {id, path, {}, false};
    }
    if (config.currentId.isEmpty() || config.currentId == id) selectComponent(config, id);
    return true;
}

QString registerInstall(ComponentConfig& config, ComponentKind kind, const InstallResult& result) {
    const auto path = result.installedPath + (kind == ComponentKind::Umu ? "/umu-run" : "");
    auto id = entryAt(config, path);
    if (id.isEmpty()) {
        id = newId();
        config.entries.append({id, path, result.version, false});
    }
    QFile proof(result.installedPath + marker);
    const bool owned = proof.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                       proof.write(id.toUtf8()) == id.size() && proof.flush();
    for (auto& item : config.entries)
        if (item.id == id) item = {id, path, result.version, owned};
    if (config.currentId.isEmpty() || config.currentId == id) selectComponent(config, id);
    return id;
}

bool componentInUse(const Settings& settings, ComponentKind kind, const QString& id) {
    const auto& config = kind == ComponentKind::Umu ? settings.umu : settings.proton;
    if (config.currentId == id) return true;
    for (const auto& game : settings.games) {
        const auto& value = kind == ComponentKind::Umu ? game.umuVersion : game.protonVersion;
        if (value == id) return true;
        if (!value.isEmpty() && !value.startsWith('@') &&
            entryAt(config, componentSelection(config, kind, value)) == id) return true;
    }
    return false;
}

bool removeComponent(Settings& settings, ComponentKind kind, const QString& id, bool trash, QString& error) {
    auto& config = componentConfig(settings, kind);
    error.clear();
    if (componentInUse(settings, kind, id)) {
        error = Text::tr("请先切换全局或游戏单独指定的版本");
        return false;
    }
    for (int i = 0; i < config.entries.size(); ++i) {
        const auto& entry = config.entries[i];
        if (entry.id != id) continue;
        if (trash) {
            const auto root = directory(kind, entry.path);
            const QFileInfo receipt(root + marker);
            QFile proof(receipt.filePath());
            if (!entry.managed || QDir(root).dirName() != entry.version || QFileInfo(root).isSymLink() ||
                !receipt.isFile() || receipt.isSymLink() || !proof.open(QIODevice::ReadOnly) ||
                proof.read(128) != id.toUtf8()) {
                error = Text::tr("无法确认目录归属，仅可从列表移除");
                return false;
            }
            const auto target = normalized(root);
            for (const auto* other : {&settings.umu, &settings.proton}) {
                for (const auto& item : other->entries) {
                    if (&item == &entry) continue;
                    const auto actual = normalized(item.path);
                    if (actual == target || actual.startsWith(target + "/")) {
                        error = Text::tr("该目录中还包含其他已登记组件");
                        return false;
                    }
                }
            }
            if (!QFile::moveToTrash(root)) {
                error = Text::tr("无法移至回收站，组件已保留");
                return false;
            }
        }
        config.entries.removeAt(i);
        return true;
    }
    error = Text::tr("未找到该组件");
    return false;
}

}
