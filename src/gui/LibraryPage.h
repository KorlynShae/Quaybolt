#pragma once

#include <QWidget>

#include "Catalog.h"
#include "Settings.h"

class QLabel;
class QGridLayout;

namespace quaybolt {

// 游戏库页：每款游戏一张卡片，点击卡片进入该游戏的配置页。
class LibraryPage : public QWidget {
    Q_OBJECT
public:
    explicit LibraryPage(QWidget* parent = nullptr);

    void setArtwork(const QString& id, const QImage& image);
    void refresh(const Settings& settings);

signals:
    void gameActivated(const QString& gameId);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    QLabel* count_ = nullptr;
    QWidget* cardsContainer_ = nullptr;
    QGridLayout* cardsLayout_ = nullptr;
    QList<QWidget*> cards_;
    QMap<QString, QImage> artwork_;
    QMap<QString, class Scenery*> posters_;
    int columns_ = 0;
    void arrangeCards();
};

}  // namespace quaybolt
