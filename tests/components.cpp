#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include "ComponentRegistry.h"
#include "Launch.h"

using namespace quaybolt;

static bool executable(const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("stub") == 4 &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::ExeOwner);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    qputenv("QUAYBOLT_DATA_HOME", temp.path().toUtf8());
    qputenv("XDG_DATA_HOME", temp.path().toUtf8());
    const auto kind = ComponentKind::Umu;
    auto legacy = makeDefaultSettings();
    legacy.umu.installRoot = temp.filePath("old");
    legacy.umu.path = temp.filePath("external/umu-run");
    const auto other = temp.filePath("old/1.0/umu-run");
    if (!executable(legacy.umu.path) || !executable(other)) return 2;
    legacy.game("hsr").umuVersion = "1.0";
    if (!legacy.save()) return 3;
    auto settings = Settings::load();
    if (settings.umu.entries.size() != 2 || settings.umu.path != legacy.umu.path ||
        settings.umu.currentId.isEmpty()) return 4;
    const auto original = settings.umu.currentId;
    const auto gameId = settings.game("hsr").umuVersion;
    settings.umu.installRoot = temp.filePath("new");
    if (!settings.save()) return 5;
    settings = Settings::load();
    if (settings.umu.currentId != original || resolvedUmuPath(settings, *findGame("hsr")) != other) return 6;
    QString err;
    if (removeComponent(settings, kind, original, false, err) || removeComponent(settings, kind, gameId, false, err))
        return 7;
    InstallResult result;
    result.ok = true;
    result.version = "1.0";
    result.installedPath = temp.filePath("new/1.0");
    if (!executable(result.installedPath + "/umu-run")) return 8;
    auto id = registerInstall(settings.umu, kind, result);
    if (id == gameId || settings.umu.currentId != original || !selectComponent(settings.umu, id)) return 9;
    if (removeComponent(settings, kind, original, true, err) || !QFile::exists(legacy.umu.path)) return 10;
    if (!removeComponent(settings, kind, original, false, err) || !QFile::exists(legacy.umu.path)) return 11;
    if (!addExternal(settings.umu, kind, legacy.umu.path, {}, err) ||
        addExternal(settings.umu, kind, legacy.umu.path, {}, err)) return 12;
    if (!QFile::remove(other) || !executable(temp.filePath("moved/umu-run")) ||
        !addExternal(settings.umu, kind, temp.filePath("moved/umu-run"), gameId, err)) return 13;
    if (resolvedUmuPath(settings, *findGame("hsr")) != temp.filePath("moved/umu-run")) return 14;
    if (removeComponent(settings, kind, id, true, err)) return 15;
    if (!selectComponent(settings.umu, gameId)) return 16;
    if (!QFile::remove(result.installedPath + "/.quaybolt-component") ||
        removeComponent(settings, kind, id, true, err) || !QFile::exists(result.installedPath)) return 17;
    result.version = "2.0";
    result.installedPath = temp.filePath("new/2.0");
    if (!executable(result.installedPath + "/umu-run")) return 19;
    const auto removable = registerInstall(settings.umu, kind, result);
    if (!removeComponent(settings, kind, removable, true, err) || QFileInfo::exists(result.installedPath))
        return 20;
    auto& proton = settings.proton;
    const auto dir = temp.filePath("proton/11.0-18");
    if (!executable(dir + "/proton") || !addExternal(proton, ComponentKind::Proton, dir, {}, err) ||
        proton.path != dir || !settings.save() || Settings::load().proton.path != dir) return 18;
    return 0;
}
