#pragma once
#include <QWidget>
#include <QPixmap>

namespace quaybolt {

// 游戏库和详情页共用的横幅。按实际像素密度缓存绘制结果。
class Scenery : public QWidget {
public:
    explicit Scenery(QWidget* parent);
    void setGame(const QString& id);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QString game_;
    QImage cover_;
    QPixmap cache_;
};
}
