#pragma once

#include <QWidget>

#include "ComponentPage.h"
#include "Settings.h"

class QButtonGroup;
class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
class QSpinBox;

namespace quaybolt {

// 设置页：库目录、兼容组件、两套代理。
class SettingsPage : public QWidget {
    Q_OBJECT
public:
    explicit SettingsPage(QWidget* parent = nullptr);

    void setEditingEnabled(bool enabled);
    void setSettings(const Settings& settings);
    void setLibraryRoot(const QString& path);
    // 把界面内容写回设置对象（不落盘）。
    void applyTo(Settings& settings) const;
    bool hasUnsavedEdits() const { return dirty_; }
    void markClean() { dirty_ = false; }

signals:
    void backRequested();
    void languageSelected(const QString& id);
    void themeSelected(const QString& id);
    void saveRequested();
    void libraryBrowseRequested();
    void componentChangeRequested(const ComponentChange& change);
    void installFromUrlRequested(quaybolt::ComponentKind kind, const QString& url, const QString& sha256,
                                 const QString& version);
    void installFromFileRequested(quaybolt::ComponentKind kind, const QString& path, const QString& sha256,
                                  const QString& version);
    void installRecommendedRequested(quaybolt::ComponentKind kind);

private:
    QWidget* body_ = nullptr;
    QPushButton* save_ = nullptr;
    QLineEdit* libraryRoot_ = nullptr;
    QSpinBox* shaderCache_ = nullptr;
    QComboBox* language_ = nullptr;
    QButtonGroup* themes_ = nullptr;
    ComponentPage* umu_ = nullptr;
    ComponentPage* proton_ = nullptr;
    QComboBox* componentProxyMode_ = nullptr;
    QLineEdit* componentProxyUrl_ = nullptr;
    QComboBox* gameProxyMode_ = nullptr;
    QLineEdit* gameProxyUrl_ = nullptr;
    bool dirty_ = false;
};

}  // namespace quaybolt
