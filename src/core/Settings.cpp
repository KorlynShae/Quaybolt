#include "Language.h"
#include "Settings.h"
#include "ComponentRegistry.h"
#include <QSet>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "Paths.h"

namespace quaybolt {

QString proxyModeId(ProxyMode mode) {
    switch (mode) {
        case ProxyMode::Inherit: return "inherit";
        case ProxyMode::Direct: return "direct";
        case ProxyMode::Custom: return "custom";
    }
    return "inherit";
}

QString proxyModeDisplayName(ProxyMode mode) {
    switch (mode) {
        case ProxyMode::Inherit: return Text::tr("继承环境代理");
        case ProxyMode::Direct: return Text::tr("直连");
        case ProxyMode::Custom: return Text::tr("自定义代理");
    }
    return Text::tr("继承环境代理");
}

std::optional<ProxyMode> parseProxyMode(const QString& text) {
    if (text == "inherit") return ProxyMode::Inherit;
    if (text == "direct") return ProxyMode::Direct;
    if (text == "custom") return ProxyMode::Custom;
    return std::nullopt;
}

QStringList proxyVariableNames() {
    return {"HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY",
            "http_proxy", "https_proxy", "all_proxy", "no_proxy"};
}

namespace {

QJsonObject proxyToJson(const ProxySetting& setting) {
    return {{"mode", proxyModeId(setting.mode)}, {"url", setting.url}};
}

ProxySetting proxyFromJson(const QJsonObject& object) {
    ProxySetting setting;
    setting.mode = parseProxyMode(object.value("mode").toString()).value_or(ProxyMode::Inherit);
    setting.url = object.value("url").toString();
    return setting;
}

QString regionKey(Region region) { return regionId(region); }

QJsonObject regionToJson(const RegionConfig& config) {
    QJsonObject object{{"installDir", config.installDir},
            {"winePrefix", config.winePrefix},
            {"language", config.language}};
    if (!config.legacyPrefix.isEmpty()) object.insert("legacyPrefix", config.legacyPrefix);
    return object;
}

RegionConfig regionFromJson(const QJsonObject& object) {
    RegionConfig config;
    config.installDir = object.value("installDir").toString();
    config.winePrefix = object.value("winePrefix").toString();
    config.legacyPrefix = object.value("legacyPrefix").toString();
    config.language = object.value("language").toString();
    return config;
}

QJsonObject gameToJson(const GameConfig& config) {
    QJsonObject regions;
    for (auto it = config.regions.cbegin(); it != config.regions.cend(); ++it) {
        regions.insert(it.key(), regionToJson(it.value()));
    }
    QJsonObject environment;
    for (auto it = config.environment.cbegin(); it != config.environment.cend(); ++it) {
        environment.insert(it.key(), it.value());
    }
    return {
        {"region", regionId(config.region)},
        {"regions", regions},
        {"gamescope", config.gamescope},
        {"gamescopeArgs", QJsonArray::fromStringList(config.gamescopeArgs)},
        {"args", QJsonArray::fromStringList(config.extraArgs)},
        {"env", environment},
        {"umuVersion", config.umuVersion},
        {"protonVersion", config.protonVersion},
    };
}

// 允许旧配置缺少新字段，但不能把类型错误的字段静默变成空值后写回。
bool validSettings(const QJsonObject& root) {
    auto hasType = [](const QJsonObject& obj, const char* key, QJsonValue::Type type) {
        const auto value = obj.value(key);
        return value.isUndefined() || value.type() == type;
    };
    if (!hasType(root, "libraryRoot", QJsonValue::String)) return false;
    const int cacheSize = root.value("shaderCacheGiB").toInt(-1);
    if (root.contains("shaderCacheGiB") && (cacheSize < 0 || cacheSize > Settings::maxShaderCacheGiB))
        return false;
    if (root.contains("uiLanguage") && root.value("uiLanguage").toString() != "system" &&
        voiceForLanguage(root.value("uiLanguage").toString()).isEmpty()) return false;
    if (root.contains("theme") && !QStringList{"system", "dark", "light"}.contains(root.value("theme").toString())) return false;
    for (const auto* key : {"games", "components", "proxy"}) {
        if (!hasType(root, key, QJsonValue::Object)) return false;
        for (const auto value : root.value(key).toObject()) {
            if (!value.isObject()) return false;
        }
    }
    for (const auto value : root.value("components").toObject()) {
        const auto group = value.toObject();
        if (!hasType(group, "entries", QJsonValue::Array) || !hasType(group, "currentId", QJsonValue::String))
            return false;
        QSet<QString> ids;
        for (auto item : group.value("entries").toArray()) {
            const auto obj = item.toObject();
            const auto id = obj.value("id").toString();
            if (!id.startsWith('@') || ids.contains(id) || obj.value("path").toString().isEmpty() ||
                !obj.value("version").isString() || !obj.value("managed").isBool()) return false;
            ids.insert(id);
        }
        const auto selected = group.value("currentId").toString();
        if (!selected.isEmpty() && !ids.contains(selected)) return false;
        for (const auto* key : {"path", "installRoot", "version"})
            if (!hasType(value.toObject(), key, QJsonValue::String)) return false;
    }
    for (const auto value : root.value("proxy").toObject()) {
        const auto proxy = value.toObject();
        if (!hasType(proxy, "url", QJsonValue::String) ||
            (proxy.contains("mode") && !parseProxyMode(proxy.value("mode").toString()))) return false;
    }
    for (const auto value : root.value("games").toObject()) {
        const auto game = value.toObject();
        if (!hasType(game, "regions", QJsonValue::Object) || !hasType(game, "env", QJsonValue::Object) ||
            !hasType(game, "gamescope", QJsonValue::Bool) || !hasType(game, "umuVersion", QJsonValue::String) ||
            !hasType(game, "protonVersion", QJsonValue::String) ||
            (game.contains("region") && !parseRegion(game.value("region").toString()))) return false;
        for (const auto* key : {"args", "gamescopeArgs"}) {
            if (!hasType(game, key, QJsonValue::Array)) return false;
            for (const auto arg : game.value(key).toArray()) if (!arg.isString()) return false;
        }
        for (const auto var : game.value("env").toObject()) if (!var.isString()) return false;
        for (const auto region : game.value("regions").toObject()) {
            if (!region.isObject()) return false;
            for (const auto* key : {"installDir", "winePrefix", "legacyPrefix", "language"})
                if (!hasType(region.toObject(), key, QJsonValue::String)) return false;
        }
    }
    return true;
}

GameConfig gameFromJson(const QJsonObject& object) {
    GameConfig config;
    config.region = parseRegion(object.value("region").toString()).value_or(Region::China);
    const QJsonObject regions = object.value("regions").toObject();
    for (auto it = regions.begin(); it != regions.end(); ++it) {
        config.regions.insert(it.key(), regionFromJson(it.value().toObject()));
    }
    config.gamescope = object.value("gamescope").toBool(config.gamescope);
    for (const auto& value : object.value("gamescopeArgs").toArray()) config.gamescopeArgs << value.toString();
    for (const auto& value : object.value("args").toArray()) config.extraArgs << value.toString();
    const QJsonObject environment = object.value("env").toObject();
    for (auto it = environment.begin(); it != environment.end(); ++it) {
        config.environment.insert(it.key(), it.value().toString());
    }
    config.umuVersion = object.value("umuVersion").toString();
    config.protonVersion = object.value("protonVersion").toString();
    return config;
}

void resolvePrefixes(Settings& settings) {
    for (const auto& game : ::quaybolt::games()) {
        auto& config = settings.games[game.id];
        const auto prefixOverride = config.environment.take("WINEPREFIX");
        for (const auto region : {Region::China, Region::Global}) {
            const auto key = regionId(region);
            if (!config.regions.contains(key))
                config.regions.insert(key, settings.regionConfig(game, region));
            auto& entry = config.regions[key];
            const auto target = paths::defaultPrefix(game.id, region);
            const auto old = prefixOverride.isEmpty() ? entry.winePrefix : prefixOverride;
            if (!old.isEmpty() && QDir::cleanPath(old) != target)
                entry.legacyPrefix = old;
            const auto flat = paths::flatPrefix(game.id, region);
            if (QFileInfo(target + "/user.reg").isFile() && QFileInfo(target + "/system.reg").isFile() &&
                QFileInfo(target + "/drive_c").isDir())
                entry.legacyPrefix.clear();
            else if (QFileInfo(flat + "/user.reg").isFile() &&
                     (entry.legacyPrefix.isEmpty() || !QFileInfo::exists(entry.legacyPrefix)))
                entry.legacyPrefix = flat;
            entry.winePrefix = target;
        }
    }
}

}  // namespace

Settings makeDefaultSettings() {
    Settings settings;
    settings.libraryRoot = paths::defaultLibraryRoot();
    for (const auto& game : ::quaybolt::games()) {
        GameConfig config;
        config.region = Region::China;
        for (const Region region : {Region::China, Region::Global}) {
            RegionConfig regionConfig;
            regionConfig.installDir = paths::libraryGameDir(settings.libraryRoot, game, region);
            regionConfig.winePrefix = paths::defaultPrefix(game.id, region);
            config.regions.insert(regionKey(region), regionConfig);
        }
        settings.games.insert(game.id, config);
    }
    return settings;
}

QString Settings::startupLanguage() {
    // 正常加载配置会初始化游戏名称，必须先读取语言并安装翻译器。
    QFile file(paths::configFile());
    if (file.open(QIODevice::ReadOnly)) {
        const auto object = QJsonDocument::fromJson(file.readAll()).object();
        if (validSettings(object)) return resolveLanguage(object.value("uiLanguage").toString());
    }
    return resolveLanguage("system");
}

Settings Settings::load() {
    QString warning;
    return load(&warning);
}

Settings Settings::load(QString* warning) {
    Settings settings = makeDefaultSettings();
    const QString file = paths::configFile();
    QFile handle(file);
    if (!handle.exists()) {
        resolvePrefixes(settings);
        migrateComponents(settings);
        return settings;
    }
    if (!handle.open(QIODevice::ReadOnly)) {
        settings.recoveryRequired = true;
        if (warning != nullptr) *warning = Text::tr("无法读取配置 ") + file + "：" + handle.errorString();
        return settings;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(handle.readAll(), &parseError);
    if (handle.error() != QFileDevice::NoError || parseError.error != QJsonParseError::NoError ||
        !document.isObject()) {
        settings.recoveryRequired = true;
        if (warning != nullptr) {
            *warning = Text::tr("配置文件格式有误，已改用默认配置：") + file + "（" + parseError.errorString() + "）";
        }
        return settings;
    }

    const QJsonObject root = document.object();
    if (!validSettings(root)) {
        settings.recoveryRequired = true;
        if (warning) *warning = Text::tr("配置字段格式有误：") + file;
        return settings;
    }
    settings.shaderCacheGiB = root.value("shaderCacheGiB").toInt(Settings::defaultShaderCacheGiB);
    settings.uiLanguage = root.value("uiLanguage").toString("system");
    settings.theme = root.value("theme").toString("system");
    settings.libraryRoot = root.value("libraryRoot").toString(settings.libraryRoot);
    if (settings.libraryRoot.isEmpty()) settings.libraryRoot = paths::defaultLibraryRoot();

    const QJsonObject components = root.value("components").toObject();
    for (auto kind : {ComponentKind::Umu, ComponentKind::Proton}) {
        auto& config = componentConfig(settings, kind);
        const auto obj = components.value(componentKindId(kind)).toObject();
        config.installRoot = obj.value("installRoot").toString();
        config.indexed = obj.contains("entries");
        if (!config.indexed) {
            config.path = obj.value("path").toString();
            config.version = obj.value("version").toString();
        }
        for (auto value : obj.value("entries").toArray()) {
            const auto item = value.toObject();
            config.entries.append({item.value("id").toString(), item.value("path").toString(),
                                   item.value("version").toString(), item.value("managed").toBool()});
        }
        selectComponent(config, obj.value("currentId").toString());
    }

    const QJsonObject proxy = root.value("proxy").toObject();
    settings.componentProxy = proxyFromJson(proxy.value("components").toObject());
    settings.gameProxy = proxyFromJson(proxy.value("games").toObject());

    const QJsonObject gameObjects = root.value("games").toObject();
    for (auto it = gameObjects.begin(); it != gameObjects.end(); ++it) {
        settings.games.insert(it.key(), gameFromJson(it.value().toObject()));
    }
    // 新版本新增的游戏也补上默认配置。
    for (const auto& game : ::quaybolt::games()) {
        if (!settings.games.contains(game.id)) {
            settings.games.insert(game.id, makeDefaultSettings().games.value(game.id));
        }
    }
    resolvePrefixes(settings);
    migrateComponents(settings);
    return settings;
}

bool Settings::save(QString* error) const {
    if (recoveryRequired) {
        if (error) *error = Text::tr("原配置读取失败，自动保存已暂停。请在设置页保存以备份原文件并恢复。");
        return false;
    }
    QString ensureError;
    if (paths::ensureDir(paths::appDataDir(), &ensureError).isEmpty()) {
        if (error != nullptr) *error = ensureError;
        return false;
    }

    QJsonObject components;
    auto store = [&](const QString& name, const ComponentConfig& config) {
        QJsonObject obj{{"installRoot", config.installRoot}, {"path", config.path}, {"version", config.version}};
        if (config.indexed) {
            QJsonArray entries;
            for (const auto& item : config.entries)
                entries.append(QJsonObject{{"id", item.id}, {"path", item.path}, {"version", item.version},
                                           {"managed", item.managed}});
            obj.insert("entries", entries);
            obj.insert("currentId", config.currentId);
        }
        components.insert(name, obj);
    };
    store("umu", umu);
    store("proton", proton);
    QJsonObject gameObjects;
    for (auto it = games.cbegin(); it != games.cend(); ++it) {
        gameObjects.insert(it.key(), gameToJson(it.value()));
    }
    const QJsonObject root{
        {"libraryRoot", libraryRoot},
        {"theme", theme},
        {"uiLanguage", uiLanguage},
        {"shaderCacheGiB", shaderCacheGiB},
        {"components", components},
        {"proxy", QJsonObject{{"components", proxyToJson(componentProxy)},
                              {"games", proxyToJson(gameProxy)}}},
        {"games", gameObjects},
    };

    QSaveFile file(paths::configFile());
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) *error = Text::tr("无法写入配置：") + file.errorString();
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error != nullptr) *error = Text::tr("保存配置失败：") + file.errorString();
        return false;
    }
    return true;
}

GameConfig& Settings::game(const QString& gameId) { return games[gameId]; }

const GameConfig* Settings::findGameConfig(const QString& gameId) const {
    const auto it = games.find(gameId);
    return it == games.end() ? nullptr : &it.value();
}

RegionConfig Settings::regionConfig(const GameDescriptor& game, Region region) const {
    if (const auto* config = findGameConfig(game.id); config != nullptr) {
        const auto it = config->regions.find(regionKey(region));
        if (it != config->regions.end()) return it.value();
    }
    RegionConfig fallback;
    fallback.installDir = paths::libraryGameDir(libraryRoot, game, region);
    fallback.winePrefix = paths::defaultPrefix(game.id, region);
    return fallback;
}

}  // namespace quaybolt
