#pragma once

#include <QString>
#include <QVector>
#include <atomic>
#include <functional>

namespace quaybolt {

// 同目录暂存。part 为空表示撤下已废弃文件，md5 为此时必须再次匹配的旧内容。
struct UpdateEntry {
    QString path;
    QString part;
    QString md5;
    qint64 size;
};

// 供界面提示中断状态，实际恢复仍由加锁后的 recoverUpdate 执行。
bool hasPendingUpdate(const QString& root);

// 以下操作均要求调用方已持有安装目录独占锁。
QString updateStatePath(const QString& root);
bool recoverUpdate(const QString& root, bool readOnly, QString* error);
bool publishUpdate(const QString& root, const QVector<UpdateEntry>& entries,
                   const std::atomic_bool& cancel, QString& error,
                   const std::function<void(int, int)>& progress, bool* recoveryFailed = nullptr);
}
