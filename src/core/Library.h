#pragma once

#include <QString>

#include "Settings.h"

namespace quaybolt {

bool isDedicatedGameDirectory(const Settings& settings, const GameDescriptor& game,
                              Region region, const QString& path);

// 仅在成功移走安装目录之后清理该安装生成的缓存与索引。
bool clearInstallationData(const GameDescriptor& game, Region region,
                           const QString& cache, const QString& index);

// 仅检查各区服的标准目录，不创建目录或移动游戏文件。
void discoverLibraryGames(Settings& settings);

// 按文档建立或复用游戏库结构：
//   <root>/<英文游戏名>/<china|global>
// 选中目录名已经是 games 时直接作为根目录，不再嵌套一层。
// 已存在的目录原样保留，已有普通文件不会被删除。
// 同时为没有设置路径的区服填入默认目录，并补齐默认前缀。
// 失败时不修改 settings，返回 false 并给出原因。
bool prepareLibrary(const QString& root, Settings& settings, QString* error);

}  // namespace quaybolt
