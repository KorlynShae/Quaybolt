#include "Scenery.h"

#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <cmath>

namespace quaybolt {
namespace {
// 画面坐标系宽 1100，地平线随横幅高度移动。
void mountains(QPainter& p, QRandomGenerator& rng, const QColor& color, double base,
               double amplitude, double phase, bool trees) {
    QPolygonF ridge;
    p.setBrush(color);
    p.setPen(Qt::NoPen);
    for (int x = 0; x <= 1100; x += 2) {
        double y = base + amplitude * (std::sin(x * .013 + phase) + .3 * std::sin(x * .047 + phase)
                      + .13 * std::sin(x * .088)) + rng.generateDouble() * 4;
        ridge << QPointF(x,y);
        if (trees && rng.bounded(3)) {
            const double size = 4 + rng.bounded(24);
            ridge << QPointF(x + 1, y - size) << QPointF(x + 3, y + 2);
        }
    }
    ridge << QPointF(1100, 600) << QPointF(0, 600);
    p.drawPolygon(ridge, Qt::WindingFill);
}

void valley(QPainter& p, QRandomGenerator& rng, double h) {
    QLinearGradient sky(0, 0, 0, h);
    sky.setColorAt(0, QColor("#418cb6"));
    sky.setColorAt(.48, QColor("#9cdacb"));
    sky.setColorAt(.75, QColor("#ffe0a9"));
    sky.setColorAt(1, QColor("#efa978"));
    p.fillRect(QRectF(0, 0, 1100, h), sky);
    const QPointF sun(753, h * .43);
    QRadialGradient glow(sun, 300);
    glow.setColorAt(0, QColor("#fff6c0"));
    glow.setColorAt(.45, QColor(255,222,145,135));
    glow.setColorAt(1, Qt::transparent);
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(sun, 300, 300);
    p.setBrush(QColor("#fffad7"));
    p.drawEllipse(sun, h * .175, h * .175);
    // 风吹成层的薄云
    for (int i = 0; i < 45; ++i) {
        double x = rng.bounded(1150), y = h * (.04 + rng.generateDouble() * .52);
        p.setBrush(QColor(255, 253, 221, rng.bounded(25, 95)));
        p.drawEllipse(QPointF(x, y), rng.bounded(30, 145) * 1., rng.generateDouble() * 3);
    }
    mountains(p, rng, QColor("#83b4b1"), h * .61, h * .12, -2, false);
    mountains(p, rng, QColor("#549499"), h * .72, h * .15, 4.3, false);
    mountains(p, rng, QColor("#33767e"), h * .83, h * .15, 3.5, false);
    // 远处的飞鸟
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#315967"), 1.4));
    for (auto pt : {QPointF(610, .30*h), QPointF(636, .24*h), QPointF(659, .34*h), QPointF(810, .32*h)}) {
        QPainterPath bird;
        bird.moveTo(pt - QPointF(9, 3));
        bird.quadTo(pt - QPointF(3, 3), pt + QPointF(0, 2));
        bird.quadTo(pt + QPointF(3, -3), pt + QPointF(8, -4));
        p.drawPath(bird);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#214e5c"));
    // 山脊上的风车和小屋
    p.save();
    p.translate(910, h * .68);
    p.scale(std::min(h, 350.0) / 280, std::min(h, 350.0) / 280);
    p.drawPolygon(QPolygonF{{-17, 1}, {-10, -65}, {10, -65}, {17, 1}});
    p.drawPolygon(QPolygonF{{-14, -64}, {0, -80}, {14, -64}});
    p.fillRect(-18, -32, 36, 4, QColor("#214e5c"));
    for (int x : {26, 58, -54}) {
        p.drawRect(x, -19, 26, 21);
        p.drawPolygon(QPolygonF{{x - 3., -18}, {x + 13., -31}, {x + 29., -18}});
        p.fillRect(x + 6, -15, 5, 6, QColor("#ffe59c"));
    }
    p.translate(0, -63);
    p.rotate(31);
    for (int i = 0; i < 4; ++i) {
        p.drawPolygon(QPolygonF{{0,0},{-1,-62},{-12,-62},{-7,-26},{-2,-25}});
        p.rotate(90);
    }
    p.restore();
    QPainterPath hill;
    hill.moveTo(1100,h*.55);
    hill.cubicTo(1020,h*.8,910,h*.53,816,h*.77);
    hill.lineTo(620,h);
    hill.lineTo(1100,h);
    p.drawPath(hill);
    mountains(p, rng, QColor("#123949"), h * 1.04, h * .14, 3.0, true);
}

void orbit(QPainter& p, QRandomGenerator& rng, double h) {
    QLinearGradient sky(0, 0, 0, h);
    sky.setColorAt(0, QColor("#121b4a"));
    sky.setColorAt(.48, QColor("#4d509e"));
    sky.setColorAt(.8, QColor("#ce82ae"));
    sky.setColorAt(1, QColor("#ffb58d"));
    p.fillRect(QRectF(0,0,1100,h), sky);
    for (int i = 0; i < 440; ++i) {
        const double x = rng.bounded(1100), y = h*rng.generateDouble()*.82;
        p.setPen(QPen(QColor(233,249,255,rng.bounded(55,245)), rng.generateDouble()*1.8));
        p.drawPoint(QPointF(x, y));
        if (i % 42 == 0) {
            p.drawLine(QPointF(x - 3, y), QPointF(x + 3, y));
            p.drawLine(QPointF(x, y - 5), QPointF(x, y + 5));
        }
    }
    p.save();
    p.translate(837, h * .32);
    p.scale(std::min(h, 350.0) / 282, std::min(h, 350.0) / 282);
    p.rotate(-17);
    QRadialGradient glow(0,0,186);
    glow.setColorAt(0, QColor("#95cfff"));
    glow.setColorAt(.5, QColor(128,199,255,115));
    glow.setColorAt(1, Qt::transparent);
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(QPointF(),186,186);
    const QRectF ring(-208,-31,416,62);
    auto rings = [&](int start) {
        for (int i : {0, 8, 15, 23, 37}) {
            p.setPen(QPen(QColor(208,238,255,i == 15 ? 124 : 186), i == 15 ? 6 : 1.2));
            p.drawArc(ring.adjusted(i, i*.19, -i, -i*.19), start * 16, 180 * 16);
        }
    };
    rings(0);
    QRadialGradient planet(31,49,148);
    planet.setColorAt(0, QColor("#35386e"));
    planet.setColorAt(.68, QColor("#626bc3"));
    planet.setColorAt(.94, QColor("#99e6fa"));
    planet.setColorAt(1, QColor("#e7faff"));
    p.setBrush(planet);
    p.setPen(QPen(QColor("#acf1ff"),1.4));
    p.drawEllipse(QPointF(),92,92);
    rings(180);
    p.restore();
    for (const auto& point : {QPointF(515,h*.42), QPointF(610,h*.32), QPointF(1007,h*.38)}) {
        const auto end = point + QPointF(136,-61);
        QLinearGradient trail(point,end);
        trail.setColorAt(0, QColor("#d5ffff"));
        trail.setColorAt(1, Qt::transparent);
        p.setPen(QPen(trail, 1.6));
        p.drawLine(point,end);
    }
    mountains(p, rng, QColor("#60538a"), h*.82, h*.1, 4.2, false);
    mountains(p, rng, QColor("#333764"), h*.94, h*.14, 4, false);
    // 高架桥和列车
    p.save();
    p.translate(775,h*.79);
    p.rotate(-3);
    p.scale(std::min(h, 350.0)/280,std::min(h, 350.0)/280);
    const QColor ink("#151f44");
    p.fillRect(-750,0,1600,7,ink);
    for (int i = -700; i < 800; i += 88) {
        p.fillRect(i,6,8,180,ink);
        p.fillRect(i-8,6,24,6,ink);
    }
    p.setBrush(ink);
    p.setPen(Qt::NoPen);
    for (int i = -180; i < 180; i += 72) {
        p.drawRoundedRect(QRectF(i,-20,70,21),4,4);
        for (int j = 6; j < 62; j += 10)
            p.fillRect(i+j,-15,6,7,QColor("#ffdaa1"));
    }
    p.drawPolygon(QPolygonF{{-178,-20},{-208,-6},{-208,0},{-177,0}});
    p.fillRect(-208,-7,8,3,QColor("#fff5c2"));
    p.restore();
    mountains(p, rng, QColor("#101933"), h*1.12, h*.25, 2.7, false);
}
}

Scenery::Scenery(QWidget* parent) : QWidget(parent) {}

void Scenery::setGame(const QString& id) {
    cover_ = QImage(":/covers/" + id + ".png");
    game_ = id;
    cache_ = {};
    update();
}

void Scenery::paintEvent(QPaintEvent*) {
    const auto dpr = devicePixelRatioF();
    if (cache_.size() != size() * dpr || cache_.devicePixelRatio() != dpr) {
        cache_ = QPixmap(size() * dpr);
        cache_.setDevicePixelRatio(dpr);
        cache_.fill(Qt::transparent);
        QPainter p(&cache_);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        const bool portrait = height() > width();
        const int radius = portrait ? 12 : 18;
        clip.addRoundedRect(rect(), radius, radius);
        p.setClipPath(clip);
        // 竖版默认插画聚焦在风车或轨道，详情页仍展示完整横幅。
        const bool cropScene = portrait && cover_.isNull();
        const double scale = cropScene ? height() / 550. : width() / 1100.;
        p.scale(scale, scale);
        if (cropScene) p.translate(width() / (2 * scale) - (game_ == "genshin" ? 800 : 828), 0);
        const double h = height() / scale;
        QRandomGenerator rng(129);
        if (!cover_.isNull()) {
            const QRectF target(0, 0, 1100, h);
            QSizeF crop = target.size().scaled(cover_.size(), Qt::KeepAspectRatio);
            QRectF source(QPointF(), crop);
            source.moveCenter(QRectF(cover_.rect()).center());
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.fillRect(target, QColor("#14243b"));
            p.drawImage(target, cover_, source);
        } else if (game_ == "genshin") valley(p, rng, h);
        else orbit(p, rng, h);
        p.resetTransform();
        QLinearGradient shade(0, 0, portrait ? 0 : width() * .63, portrait ? height() : 0);
        if (portrait) {
            shade.setColorAt(.68, Qt::transparent);
            shade.setColorAt(1, QColor(6, 15, 35, 112));
        } else {
            shade.setColorAt(0, QColor(9,23,47,248));
            shade.setColorAt(.46, QColor(11,25,51,205));
            shade.setColorAt(1, Qt::transparent);
        }
        p.fillRect(rect(), shade);
    }
    QPainter(this).drawPixmap(0,0,cache_);
}
}
