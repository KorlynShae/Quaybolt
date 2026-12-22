#pragma once

#include <QObject>

#include <atomic>
#include <QString>
#include <QVersionNumber>

#include "Catalog.h"
#include "Settings.h"

namespace quaybolt {

struct VersionInfo {
    bool ok = false;
    QString local;    // 由本地可执行文件 md5 匹配出的版本
    QString latest;   // 正式下载分支版本
    QString gameId;   // 官方游戏 ID
    QString error;    // 失败或无法识别时的原因
    QString source;   // 使用的接口（不含凭据）
    QString proxyNote;
    QString upcoming;
    bool preloaded = false;

    bool updateAvailable() const {
        const auto installed = QVersionNumber::fromString(local);
        return ok && !installed.isNull() && installed < QVersionNumber::fromString(latest);
    }
};
// 查询官方版本列表，并用本地可执行文件的 md5 反查本地版本。
// 请求走「游戏下载代理」设置；直连时显式关闭代理。
class VersionQuery : public QObject {
    Q_OBJECT
public:
    VersionQuery(QString gameId, Region region, QString installDir, ProxySetting proxy,
                 QObject* parent = nullptr);

    void requestCancel();

public slots:
    void run();

signals:
    void finished(quaybolt::VersionInfo info);

private:
    QString gameId_;
    Region region_;
    QString installDir_;
    ProxySetting proxy_;
    std::atomic_bool cancel_{false};
};

}  // namespace quaybolt

Q_DECLARE_METATYPE(quaybolt::VersionInfo)
