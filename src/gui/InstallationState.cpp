#include "InstallationState.h"

#include <QCryptographicHash>
#include <QDir>
#include "Paths.h"

namespace quaybolt {

InstallationState::InstallationState()
    : cache_(paths::appDataDir() + "/maintenance.ini", QSettings::IniFormat) {}

QString InstallationState::key(const QString& id, Region region, const QString& directory) {
    const QDir dir(directory);
    auto path = dir.canonicalPath();
    if (path.isEmpty()) path = dir.absolutePath();
    const auto hash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    return id + "-" + regionId(region) + "-" + QString::fromLatin1(hash);
}

void InstallationState::checkedVersion(const QString& key, const VersionInfo& info) {
    if (!info.ok || info.local.isEmpty() || info.latest.isEmpty()) return;
    if (info.local == info.latest) cache_.remove(key + "/update");
    else cache_.setValue(key + "/update", true);
}

void InstallationState::verified(const QString& key, const VerifyReport& report, bool official) {
    if (report.status == VerifyReport::Status::Problems) {
        cache_.setValue(key + (official ? "/official" : "/local"), true);
    } else if (report.status == VerifyReport::Status::Passed) {
        // 本地清单没有覆盖语音包，不能解除官方校验发现的问题。
        cache_.remove(key + "/local");
        if (official) cache_.remove(key + "/official");
    }
}

void InstallationState::installed(const QString& key) {
    cache_.remove(key);
}

GameAction InstallationState::action(const QString& key, bool executable, bool incomplete) const {
    if (incomplete) return GameAction::Repair;
    if (!executable) return GameAction::Download;
    if (cache_.contains(key + "/local") || cache_.contains(key + "/official")) return GameAction::Repair;
    return cache_.contains(key + "/update") ? GameAction::Update : GameAction::Ready;
}

}
