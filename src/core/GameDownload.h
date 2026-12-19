#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>

#include "Catalog.h"
#include "Http.h"
#include "Settings.h"
#include "Sophon.h"

namespace quaybolt {

class GamePatch;

struct DownloadReport {
    bool ok = false;
    bool canceled = false;
    bool dryRun = false;
    QString error;
    QString version;
    int filesTotal = 0;
    int filesNeeded = 0;
    int filesDone = 0;
    int filesFailed = 0;
    qint64 bytesTotal = 0;      // 待处理的压缩字节，含复用部分
    qint64 bytesPlanned = -1;  // 预览阶段核对分块后的下载量
    qint64 spaceNeeded = 0;
    qint64 spaceAvailable = -1;
    qint64 bytesDownloaded = 0;
    int cachedBundles = 0;
    int patchedFiles = 0;
    int patchFallbacks = 0;
    qint64 bytesPatched = 0;   // 差分合成并复核通过的文件对应的压缩分块量
    qint64 bytesReused = 0;    // 从旧文件复用所节省的压缩字节
    qint64 bytesResumed = 0;   // 从断点续传所节省的压缩字节
    QStringList failures;       // 最多保留 50 条
    QStringList notes;
    QStringList patchNotes;
    QStringList voices;
    QString initialVoice;
    QStringList obsolete;
};
// 用官方 Sophon 清单下载或修复游戏本体：
// 取分支 → 取构建 → 下载并解压清单 → 找出缺失/损坏文件 → 并行下载分块 →
// 按偏移写入 → 校验每个分块和每个文件。索引和恢复日志写入启动器数据目录。
class GameDownloader : public QObject {
    Q_OBJECT
public:
    // category 对应官方清单的 matching_field："game" 或语音包 "zh-cn"/"en-us" 等。
    GameDownloader(QString gameId, Region region, QString installDir, ProxySetting proxy, int jobs,
                   bool fullVerify, bool dryRun, QString category = "game", QObject* parent = nullptr);

    void setInitialVoice(const QString& id) { initialVoice_ = id; }
    void setPatchSource(const QString& base, const QString& preTarget = {}) {
        baseVersion_ = base;
        preTarget_ = preTarget;
    }
    void requestCancel();
    void setPaused(bool paused) { transfer_.setPaused(paused); }
    void setRateLimit(qint64 bytesPerSecond) { transfer_.setLimit(bytesPerSecond); }
    // 启动前启用。收到 planReady 后从界面线程直接调用 confirmPlan 或 requestCancel。
    void requireConfirmation() { confirm_ = true; }
    void confirmPlan();
    // 只获取清单，不进行扫描或写入。
    bool readManifest(QVector<SophonAsset>& assets, QString& version, QString& error,
                      std::atomic_bool& cancel);
    // 已取得的清单也可直接执行，供离线回归测试使用。
    void runWithManifest(QVector<SophonAsset> assets, const QString& chunkPrefix, const QString& version = {},
                         GamePatch* preparedPatch = nullptr);

public slots:
    void run();

signals:
    void log(const QString& line);
    void scanning(int checked, int total);
    void transferStats(qint64 bytesPerSecond, qint64 secondsLeft, bool paused);
    void publishing(int checked, int total);
    void patching(int files, int total, qint64 received);
    void planning(int checked, int total);
    void planReady(quaybolt::DownloadReport plan);
    void progress(qint64 processed, qint64 total, int filesDone, int filesTotal, qint64 received);
    void finished(quaybolt::DownloadReport report);

private:
    bool predownload(DownloadReport& report);
    QString baseVersion_, preTarget_;
    void processManifest(bool fetch, GamePatch* preparedPatch = nullptr);
    bool fetchManifest(QString* error, std::atomic_bool& cancel);
    bool isNeeded(const QString& path, const SophonAsset& asset) const;

    QString gameId_;
    Region region_;
    QString installDir_;
    ProxySetting proxy_;
    int jobs_ = 16;
    bool fullVerify_ = false;
    bool dryRun_ = false;
    std::atomic_bool cancel_{false};
    TransferControl transfer_;
    bool confirm_ = false;
    std::atomic_bool decided_{false};

    QString chunkPrefix_;
    QString manifestVersion_;
    QString manifestSource_;
    QString category_;
    QString initialVoice_;
    QVector<SophonAsset> assets_;
};

}  // namespace quaybolt

Q_DECLARE_METATYPE(quaybolt::DownloadReport)
