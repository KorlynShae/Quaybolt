#pragma once
#include "Settings.h"
#include <QScrollArea>
#include <QThreadPool>
#include <atomic>

namespace quaybolt {

class GameBackdrop final : public QScrollArea {
    Q_OBJECT
public:
    explicit GameBackdrop(QWidget* parent);
    ~GameBackdrop() override;
    void loadAtStartup(const QString& language, const ProxySetting& proxy);
    void select(const QString& game, Region region);
    static QString imageUrl(const QByteArray& response, const QString& id);

signals:
    void imageAvailable(const QString& id, const QImage& image);

protected:
    void paintEvent(QPaintEvent*) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    void loadRegion(Region region, const QString& api, const ProxySetting& proxy);
    void present(const QString& id, const QImage& image);
    QThreadPool pool_;
    std::atomic_bool cancel_{false};
    QMap<QString, QImage> images_;
    QString selected_;
};
}
