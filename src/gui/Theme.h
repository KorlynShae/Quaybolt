#pragma once

#include <QObject>
#include <QIcon>
#include <QPalette>

class QWidget;
class QDBusVariant;

namespace quaybolt {

class Theme : public QObject {
    Q_OBJECT
public:
    explicit Theme(QObject* parent);
    void select(const QString& mode);
    static void tone(QWidget* widget, const QString& name);
    static QIcon icon(const QString& name);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void refresh();
    QString mode_;
    QPalette system_;
    int portal_ = 0;
    bool changing_ = false;

#ifdef QUAYBOLT_PORTAL
private slots:
    void appearance(const QString& group, const QString& key, const QDBusVariant& value);
#endif
};

}
