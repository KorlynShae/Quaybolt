#pragma once

#include "Settings.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>

namespace quaybolt {

// 本地 pkg_version、自定义 JSON 和官方 Sophon 清单共用的只读校验条目。
struct ManifestEntry {
    QString path;   // 相对游戏目录
    qint64 size = 0;
    QString md5;    // 小写十六进制
};

struct Manifest {
    bool ok = false;
    QString source;      // 清单来源说明
    QString version;     // 本地版本（.version）
    QString error;
    QVector<ManifestEntry> entries;
};

// 读取 <gameDir>/pkg_version，并读取 <gameDir>/.version。
Manifest loadPkgVersion(const QString& gameDir);
// 读取自定义 JSON 清单，格式：{"version":"…","files":[{"path":"…","size":1,"md5":"…"}]}
Manifest loadJsonManifest(const QString& path);

struct VerifyIssue {
    enum class Kind { Missing, SizeMismatch, HashMismatch, Unreadable };
    Kind kind = Kind::Missing;
    QString path;
    qint64 expectedSize = 0;
    qint64 actualSize = 0;
    QString expectedHash;
    QString actualHash;
    QString detail;
};

struct VerifyReport {
    enum class Status { Passed, Problems, Incomplete, Canceled };
    Status status = Status::Incomplete;
    QString statusText;
    QString version;
    QString manifestSource;
    QString error;
    int total = 0;
    int checked = 0;
    int missing = 0;
    int sizeMismatch = 0;
    int hashMismatch = 0;
    int unreadable = 0;
    int unverified = 0;   // 清单缺少可用哈希，只核对了大小
    qint64 bytesTotal = 0;
    qint64 bytesChecked = 0;
    QVector<VerifyIssue> issues;   // 最多保留 500 条，避免界面卡顿
    int issuesTruncated = 0;
    QStringList notes;
};


// 只读校验。放到独立线程运行，进度通过信号回传，支持取消。
class Verifier : public QObject {
    Q_OBJECT
public:
    // voiceSummary 为空时不追加语音包提示。
    Verifier(QString gameDir, QString customManifestPath, QString voiceSummary = {},
             QObject* parent = nullptr);

    void requestCancel();
    void setLocalTarget(const GameDescriptor& game, Region region);
    void useOfficialManifest(const QString& game, Region region, const ProxySetting& proxy);

public slots:
    void run();

signals:
    void log(const QString& message);
    void progress(int checked, int total, qint64 bytesChecked, qint64 bytesTotal);
    void finished(quaybolt::VerifyReport report);

private:
    Manifest officialManifest();
    QString gameId_;
    bool official_ = false;
    Region region_ = Region::China;
    ProxySetting proxy_;
    QString gameDir_;
    QString customManifest_;
    QString voiceSummary_;
    std::atomic_bool cancel_{false};
};

}  // namespace quaybolt

Q_DECLARE_METATYPE(quaybolt::VerifyReport)
