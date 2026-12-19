#pragma once

#include <QSettings>
#include "Verify.h"
#include "VersionQuery.h"

namespace quaybolt {

enum class GameAction { InvalidPath, Download, Update, Repair, Ready };

// 仅持久化会阻止启动的已知问题。版本检查与文件校验不能互相清除结果。
class InstallationState {
public:
    InstallationState();
    static QString key(const QString& id, Region region, const QString& directory);
    void checkedVersion(const QString& key, const VersionInfo& info);
    void verified(const QString& key, const VerifyReport& report, bool official);
    void installed(const QString& key);
    GameAction action(const QString& key, bool executable, bool incomplete) const;

private:
    QSettings cache_;
};
}
