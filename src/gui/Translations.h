#pragma once

#include <QTranslator>
#include <QLibraryInfo>

#include "Language.h"

namespace quaybolt {

// 初始化游戏列表和窗口之前加载，翻译器需在应用运行期间保持有效。
class Translations {
public:
    explicit Translations(const QString& language) {
        const QLocale locale(language);
        if (qt_.load(locale, "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            QCoreApplication::installTranslator(&qt_);
        if (language != "zh" && app_.load(":/i18n/quaybolt_" + language + ".qm"))
            QCoreApplication::installTranslator(&app_);
    }

private:
    QTranslator qt_, app_;
};

}  // namespace quaybolt
