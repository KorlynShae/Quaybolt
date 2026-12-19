#include "Language.h"
#include "Catalog.h"

namespace quaybolt {

QString officialGameId(const QString& gameId, Region region) {
    if (gameId == "genshin") return region == Region::China ? "1Z8W5NHUQb" : "gopR6Cufr3";
    if (gameId == "hsr") return region == Region::China ? "64kMb5iAWu" : "4ziysqXOQ8";
    return {};
}

QString regionId(Region region) { return region == Region::China ? "china" : "global"; }

QString regionDisplayName(Region region) { return region == Region::China ? Text::tr("国服") : Text::tr("国际服"); }

std::optional<Region> parseRegion(const QString& text) {
    if (text == "china") return Region::China;
    if (text == "global") return Region::Global;
    return std::nullopt;
}

QString GameDescriptor::executableFor(Region region) const {
    return region == Region::China ? chinaExe : globalExe;
}

// 区服目录直接包含游戏可执行文件。星穹铁道使用 UMU 默认的 GAMEID。
const QVector<GameDescriptor>& games() {
    static const QVector<GameDescriptor> kGames = {
        {
            .id = "genshin",
            .displayName = Text::tr("原神"),
            .directoryName = "Genshin_Impact",
            // 国服用 YuanShen.exe，国际服用 GenshinImpact.exe。
            .chinaExe = "YuanShen.exe",
            .globalExe = "GenshinImpact.exe",
            .gameId = "umu-genshin",
            .voices = {"zh-cn", "en-us", "ja-jp", "ko-kr"},
        },
        {
            .id = "hsr",
            .displayName = Text::tr("崩坏：星穹铁道"),
            .directoryName = "Honkai_Star_Rail",
            .chinaExe = "StarRail.exe",
            .globalExe = "StarRail.exe",
            .gameId = {},
            .voices = {"zh-cn", "en-us", "ja-jp", "ko-kr"},
        },
    };
    return kGames;
}

const GameDescriptor* findGame(const QString& id) {
    for (const auto& game : games()) {
        if (game.id == id) return &game;
    }
    return nullptr;
}

}  // namespace quaybolt
