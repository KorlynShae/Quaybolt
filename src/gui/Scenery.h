#pragma once
#include <QWidget>
#include <QImage>

namespace quaybolt {
class Scenery : public QWidget {
public:
    explicit Scenery(QWidget* parent) : QWidget(parent) {}
    void setGame(const QString& id);
    void setImage(const QImage& image);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QImage cover_;
    bool starRail_ = false;
};
}
