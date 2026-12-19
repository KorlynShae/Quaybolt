#pragma once

#include <QObject>
#include <QStringList>
#include <atomic>
#include <QVector>

#include "Catalog.h"

namespace quaybolt {

// 已安装的语音包。语音包是独立组件，不在 pkg_version 清单的覆盖范围内。
struct VoicePack {
    QString id;        // zh-cn / en-us / ja-jp / ko-kr
    QString name;      // 中文 / 英语 / 日语 / 韩语
    QString directory;
    QStringList files;
    qint64 bytes = 0;
};

QString initialVoiceForInstall(const GameDescriptor& game, Region region, const QString& root, const QString& id);
QString voiceName(const QString& id);

class VoiceRemoval : public QObject {
    Q_OBJECT
public:
    VoiceRemoval(QString gameId, Region region, QString root, VoicePack pack)
        : gameId_(gameId), region_(region), root_(root), pack_(pack) {}
    void requestCancel() { cancel_.store(true); }
    void run();
signals:
    void progress(int percent);
    void finished(bool ok, const QString& message);
private:
    QString gameId_;
    Region region_;
    QString root_;
    VoicePack pack_;
    std::atomic_bool cancel_{false};
};

// 按游戏的已知目录结构识别语音包，需要有语音包文件或配套哈希文件。
QVector<VoicePack> detectVoicePacks(const GameDescriptor& game, Region region, const QString& installDir);
// 「中文、英语」这样的展示文本；为空时返回「未检测到」。
QString voicePackSummary(const QVector<VoicePack>& packs);

}  // namespace quaybolt
