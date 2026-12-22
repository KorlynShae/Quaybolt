#pragma once

#include <QString>

#include "Catalog.h"

namespace quaybolt::paths {

// 数据根目录：优先 QUAYBOLT_DATA_HOME，其次 XDG_DATA_HOME，最后 ~/.local/share。
QString dataHome();
// 栈跃自己的数据目录：<dataHome>/quaybolt。
QString appDataDir();
QString configFile();
QString logDir();
QString defaultLibraryRoot();
QString componentsDir();
QString prefixesDir();
QString manifestsDir();
QString downloadsDir();
QString cacheDir();

// 游戏库中的区服目录：<libraryRoot>/<英文名>/<区服>。
QString libraryGameDir(const QString& libraryRoot, const GameDescriptor& game, Region region);
// 默认前缀：<appData>/prefixes/<英文游戏名>/<区服>。
QString defaultPrefix(const QString& gameId, Region region);

// 旧版扁平路径，只用于迁移。
QString flatPrefix(const QString& gameId, Region region);

// 把用户选择的目录规范成库根目录：
// 选中的目录名是 games 时直接用它，否则用其下的 games 子目录。
QString normalizeLibraryRoot(const QString& selected);

// 确保目录存在，失败时返回空串并给出原因。
QString ensureDir(const QString& path, QString* error = nullptr);

}  // namespace quaybolt::paths
