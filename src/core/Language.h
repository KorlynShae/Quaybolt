#pragma once

#include <QCoreApplication>
#include <QLocale>
#include <QStringList>

namespace quaybolt {

// 共用同一翻译上下文，界面和后台任务使用相同的术语。
class Text {
    Q_DECLARE_TR_FUNCTIONS(Text)
};

QString resolveLanguage(const QString& setting, const QStringList& preferred = QLocale::system().uiLanguages());
QString voiceForLanguage(const QString& language);

}  // namespace quaybolt
