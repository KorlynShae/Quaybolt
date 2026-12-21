#include "Scenery.h"
#include <QPainter>
#include <QPainterPath>

namespace quaybolt {
void Scenery::setGame(const QString& id) {
    starRail_ = id == "hsr";
    setImage(QImage(":/covers/" + id + ".png"));
}

void Scenery::setImage(const QImage& image) {
    cover_ = image;
    update();
}

void Scenery::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(rect(), 12, 12);
    p.setClipPath(clip);
    if (cover_.isNull()) {
        QLinearGradient fallback(0, 0, width(), height());
        fallback.setColorAt(0, starRail_ ? QColor("#9778bd") : QColor("#62b9c7"));
        fallback.setColorAt(1, QColor("#24395b"));
        p.fillRect(rect(), fallback);
    } else {
        QRectF crop(QPointF(), QSizeF(size()).scaled(cover_.size(), Qt::KeepAspectRatio));
        crop.moveCenter(QRectF(cover_.rect()).center());
        // 横版海报的标题在左侧，竖版卡片取右侧人物，避免露出半截标题。
        if (cover_.width() > cover_.height()) crop.moveLeft(qMin(cover_.width() * 0.46, cover_.width() - crop.width()));
        p.drawImage(QRectF(rect()), cover_, crop);
    }
    QLinearGradient shade(0, 0, 0, height());
    shade.setColorAt(.62, Qt::transparent);
    shade.setColorAt(1, QColor(6, 15, 35, 112));
    p.fillRect(rect(), shade);
}
}
