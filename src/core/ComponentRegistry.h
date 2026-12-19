#pragma once

#include "Components.h"
#include "Settings.h"

namespace quaybolt {

ComponentConfig& componentConfig(Settings& settings, ComponentKind kind);
void migrateComponents(Settings& settings);
QString componentSelection(const ComponentConfig& config, ComponentKind kind, const QString& overrideId);
QString entryLabel(ComponentKind kind, const ComponentEntry& entry);
bool selectComponent(ComponentConfig& config, const QString& id);
QString registerInstall(ComponentConfig& config, ComponentKind kind, const InstallResult& result);
bool addExternal(ComponentConfig& config, ComponentKind kind, const QString& path,
                 const QString& replaceId, QString& error);
bool componentInUse(const Settings& settings, ComponentKind kind, const QString& id);
bool removeComponent(Settings& settings, ComponentKind kind, const QString& id, bool trash, QString& error);

}
