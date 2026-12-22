#pragma once

#include <QCheckBox>
#include <QPainter>
#include <QVariantAnimation>
#include <algorithm>

namespace quaybolt {
// 标签与开关使用同一个点击区域，保留键盘操作和无障碍状态。
class ToggleSwitch final : public QCheckBox {
public:
    ToggleSwitch(const QString& label, QWidget* parent) : QCheckBox(label, parent) {
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(label);
        slide_.setDuration(130);
        slide_.setEasingCurve(QEasingCurve::OutCubic);
        connect(&slide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            position_ = value.toReal();
            update();
        });
        connect(this, &QCheckBox::toggled, this, [this](bool checked) {
            slide_.stop();
            const qreal target = checked ? 1.0 : 0.0;
            if (!isVisible()) {
                position_ = target;
                return;
            }
            slide_.setStartValue(position_);
            slide_.setEndValue(target);
            slide_.start();
        });
    }

    QSize sizeHint() const override {
        return {fontMetrics().horizontalAdvance(text()) + 60, std::max(30, fontMetrics().height() + 6)};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    bool hitButton(const QPoint& point) const override { return rect().contains(point); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(palette().windowText().color());
        p.drawText(rect().adjusted(4, 0, -50, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
        if (!isEnabled()) p.setOpacity(0.55);
        const bool dark = palette().window().color().lightness() < 128;
        QColor track = isChecked() ? palette().highlight().color()
                                   : QColor(dark ? "#53627a" : "#8996ab");
        if (isEnabled() && underMouse()) track = track.lighter(110);
        if (hasFocus()) {
            p.setPen(QPen(palette().windowText().color(), 1.5));
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
        }
        p.translate(width() - 50, (height() - 30) / 2);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(QRectF(4, 4, 42, 22), 11, 11);
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(15 + 20 * position_, 15), 8, 8);
    }

private:
    QVariantAnimation slide_;
    qreal position_ = 0;
};

}  // namespace quaybolt
