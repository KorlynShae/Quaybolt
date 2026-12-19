#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

namespace quaybolt {

// 区服。首版只有国服和国际服。
enum class Region { China, Global };

QString officialGameId(const QString& gameId, Region region);
QString regionId(Region region);                        // "china" / "global"
QString regionDisplayName(Region region);               // 「国服」/「国际服」
std::optional<Region> parseRegion(const QString& text);

// 一款游戏的描述表。新增同类游戏时补一条，不新写配置页。
struct GameDescriptor {
    QString id;             // "genshin"、"hsr"
    QString displayName;    // 原神、崩坏：星穹铁道
    QString directoryName;  // Genshin_Impact、Honkai_Star_Rail
    // 相对「区服目录」的可执行文件。区服目录指安装时选定的那一层，
    // 即 YuanShen.exe / StarRail.exe 所在目录，不是游戏库根目录。
    QString chinaExe;
    QString globalExe;
    QString gameId;         // UMU 的 GAMEID，空表示不设置
    QStringList voices;     // 官方语音包标识

    QString executableFor(Region region) const;
};

const QVector<GameDescriptor>& games();
const GameDescriptor* findGame(const QString& id);

}  // namespace quaybolt
