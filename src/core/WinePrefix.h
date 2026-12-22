#pragma once

#include "Catalog.h"

namespace quaybolt {

// 空字符串表示准备成功。仅在实际启动前调用，不改动来源目录。
QString prepareWinePrefix(const GameDescriptor& game, Region region, const QString& legacy);
}
