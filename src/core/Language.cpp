#include "Language.h"

namespace quaybolt {

QString resolveLanguage(const QString& setting, const QStringList& preferred) {
    if (!voiceForLanguage(setting).isEmpty()) return setting;
    for (const QString& tag : preferred) {
        switch (QLocale(tag).language()) {
            case QLocale::Chinese: return "zh";
            case QLocale::English: return "en";
            case QLocale::Japanese: return "ja";
            case QLocale::Korean: return "ko";
            default: break;
        }
    }
    return "en";
}

QString voiceForLanguage(const QString& language) {
    if (language == "zh") return "zh-cn";
    if (language == "en") return "en-us";
    if (language == "ja") return "ja-jp";
    if (language == "ko") return "ko-kr";
    return {};
}

}  // namespace quaybolt
