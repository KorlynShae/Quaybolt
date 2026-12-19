#pragma once

#include <QWidget>
#include "ComponentRegistry.h"

class QVBoxLayout;
class QLabel;

namespace quaybolt {

struct ComponentChange {
    enum Type { Select, External, Remove, Trash, Root };
    ComponentKind kind;
    Type type;
    QString id;
    QString path;
};

class ComponentPage : public QWidget {
    Q_OBJECT
public:
    explicit ComponentPage(ComponentKind kind, QWidget* parent);
    void refresh(const Settings& settings);
signals:
    void changeRequested(const ComponentChange& change);
    void recommended(ComponentKind kind);
    void archive(ComponentKind kind, const QString& file, const QString& sha, const QString& version);
    void link(ComponentKind kind, const QString& url, const QString& sha, const QString& version);
private:
    void external(const QString& id = {});
    void install(bool online);
    QWidget* entryRow(const ComponentEntry& item, bool current, bool used);
    ComponentKind kind_;
    QVBoxLayout* list_;
    QLabel* root_;
    QString installRoot_;
};
}
