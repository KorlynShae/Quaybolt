#include "Theme.h"

#include <QApplication>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QWidget>
#ifdef QUAYBOLT_PORTAL
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusVariant>
#endif

namespace quaybolt {
Theme::Theme(QObject* parent) : QObject(parent), system_(qApp->palette()) {
    qApp->installEventFilter(this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        QTimer::singleShot(0, this, &Theme::refresh);
    });
#endif
#ifdef QUAYBOLT_PORTAL
    // Wayland 合成器下 Qt 可能没有桌面主题插件，直接监听桌面门户的外观偏好。
    // Qt 6.4 needs the D-Bus variant registered before connecting by slot name.
    qRegisterMetaType<QDBusVariant>();
    auto bus = QDBusConnection::sessionBus();
    const QString service = "org.freedesktop.portal.Desktop";
    const QString path = "/org/freedesktop/portal/desktop";
    const QString api = "org.freedesktop.portal.Settings";
    bus.connect(service, path, api, "SettingChanged", this, SLOT(appearance(QString,QString,QDBusVariant)));
    auto message = QDBusMessage::createMethodCall(service, path, api, "Read");
    message << QString("org.freedesktop.appearance") << QString("color-scheme");
    auto* watch = new QDBusPendingCallWatcher(bus.asyncCall(message, 2000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        QDBusPendingReply<QDBusVariant> reply = *watch;
        if (reply.isValid()) appearance("org.freedesktop.appearance", "color-scheme", reply.value());
        watch->deleteLater();
    });
#endif
}

#ifdef QUAYBOLT_PORTAL
void Theme::appearance(const QString& group, const QString& key, const QDBusVariant& value) {
    if (group != "org.freedesktop.appearance" || key != "color-scheme") return;
    QVariant v = value.variant();
    if (v.canConvert<QDBusVariant>()) v = v.value<QDBusVariant>().variant();
    portal_ = v.toInt();
    if (mode_ == "system") refresh();
}
#endif

bool Theme::eventFilter(QObject* object, QEvent* event) {
    if (object == qApp && event->type() == QEvent::ApplicationPaletteChange && !changing_) {
        system_ = qApp->palette();
        QTimer::singleShot(0, this, &Theme::refresh);
    }
    return false;
}

void Theme::select(const QString& mode) {
    mode_ = mode;
    refresh();
}

void Theme::tone(QWidget* widget, const QString& name) {
    if (widget->property("tone").toString() == name) return;
    widget->setProperty("tone", name);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

void Theme::refresh() {
    if (changing_ || mode_.isEmpty()) return;
    bool dark = system_.color(QPalette::Window).lightness() < 128;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto scheme = qApp->styleHints()->colorScheme();
    if (scheme != Qt::ColorScheme::Unknown) dark = scheme == Qt::ColorScheme::Dark;
#endif
    if (portal_ == 1 || portal_ == 2) dark = portal_ == 1;
    if (mode_ != "system") dark = mode_ == "dark";
    changing_ = true;
    const QString bg = dark ? "#10151f" : "#f2f5fa";
    const QString surface = dark ? "#1a2230" : "#ffffff";
    const QString field = dark ? "#131b28" : "#f8fafd";
    const QString text = dark ? "#edf2fc" : "#19263d";
    const QString secondary = dark ? "#a5b3c9" : "#5e6d84";
    const QString edge = dark ? "#303c50" : "#dce3ee";
    const QString accent = dark ? "#94bbff" : "#225bc5";
    const QString tint = dark ? "#253957" : "#e6efff";
    QPalette p = system_;
    p.setColor(QPalette::Window, bg);
    p.setColor(QPalette::Base, field);
    p.setColor(QPalette::AlternateBase, surface);
    p.setColor(QPalette::Button, surface);
    p.setColor(QPalette::ToolTipBase, surface);
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText, QPalette::ToolTipText})
        p.setColor(role, text);
    p.setColor(QPalette::Highlight, QColor("#336ad8"));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::PlaceholderText, secondary);
    qApp->setPalette(p);
    QString css = R"(
        QWidget { font-size: 14px; color: @text; }
        QMainWindow, QDialog, QScrollArea, QStackedWidget, QScrollArea > QWidget > QWidget { background: @bg; }
        QScrollArea#gameBackdrop > QWidget > QWidget { background: transparent; }
        QStackedWidget#logViews { background: transparent; }
        QFrame#gameConfiguration { background: @bg; border: none; }
        QFrame#cursorPlate { background: @glass; border: 1px solid @edge; border-radius: 17px; }
        QFrame#header QPushButton { padding: 7px 10px; }
        QPushButton#gameSettings, QPushButton#predownload { font-size: 15px; font-weight: 600; border-radius: 12px; }
        QPushButton#closeGameSettings, QPushButton#backFromSettings, QPushButton#backToLibrary { padding: 7px 12px; }
        QPushButton#backToLibrary { background: @glass; }
        QPushButton#backToLibrary:hover { background: @tint; }
        QWidget#logPanel, QWidget#taskPanel { border: 1px solid @edge; border-radius: 12px; }
        QFrame#header, QWidget#logPanel, QWidget#taskPanel { background: @surface; }
        QFrame#header { border-bottom: 1px solid @edge; }
        QPushButton#openTasks[tone="bad"] { color: @bad; }
        QLabel#brand { font-size: 20px; font-weight: 750; }
        QLabel#wordmark { font-weight: 650; font-size: 16px; color: @secondary; }
        QLabel#componentLocation { font-size: 12px; color: @secondary; }
        QLabel#componentHeading { font-size: 20px; font-weight: 650; }
        QLabel#heading { font-size: 26px; font-weight: 700; }
        QLabel#muted, QLabel#taskStatus { color: @secondary; }
        QPushButton#gameCard { padding: 0; border: 1px solid transparent; border-radius: 16px; background: transparent; }
        QPushButton#gameCard:hover { background: @surface; border-color: @edge; }
        QPushButton#gameCard:focus, QPushButton#gameCard:pressed { background: @tint; border-color: @accent; }
        QLabel#libraryTitle { color: @text; font-size: 16px; font-weight: 650; }
        QLabel#coverState { color: white; background: rgba(9,20,37,192); border-radius: 6px;
                            padding: 4px 7px; font-size: 12px; font-weight: 550; }
        QLabel#coverState[selected="true"] { background: rgba(27,79,171,228); }
        QLabel#count { color: @secondary; font-size: 14px; }
        QLabel#taskStatus[tone="bad"] { color: @bad; }
        QLabel[tone="good"] { color: @good; }
        QLabel[tone="bad"] { color: @bad; }
        QLabel[tone="warn"] { color: @warn; }
        QLabel[tone="quiet"] { color: @secondary; }
        QGroupBox { background: @surface; border: 1px solid @edge; border-radius: 14px;
                    font-size: 16px; font-weight: 650; padding: 33px 10px 8px 10px; }
        QGroupBox::title { subcontrol-origin: border; subcontrol-position: top left; left: 19px; top: 13px; }
        QGroupBox#actions { padding-top: 4px; padding-bottom: 4px; }
        QFrame#settingsSidebar { background: @surface; border: 1px solid @edge; border-radius: 14px; }
        QLabel#sectionLabel { padding: 4px 12px; font-size: 13px; color: @secondary; font-weight: 650; }
        QFrame#settingsSidebar QPushButton { background: transparent; text-align: left; border: none; padding: 10px 12px; }
        QFrame#settingsSidebar QPushButton:hover { background: @bg; }
        QFrame#settingsSidebar QPushButton:checked { background: @tint; color: @accent; font-weight: 650; }
        QGroupBox#advanced { padding-top: 28px; }
        QGroupBox#advanced::indicator { width: 13px; height: 8px; image: url(:/chevron.xpm); }
        QGroupBox#advanced::indicator:checked { image: url(:/chevron-up.xpm); }
        QPushButton { background: @surface; border: 1px solid @edge; padding: 7px 15px;
                      border-radius: 8px; font-weight: 550; }
        QPushButton:hover { background: @tint; color: @accent; }
        QPushButton:pressed { border-color: @accent; }
        QPushButton:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QLineEdit:focus, QPlainTextEdit:focus { border-color: @accent; }
        QPushButton[flat="true"] { border-color: transparent; color: @secondary; background: transparent; }
        QPushButton[flat="true"]:hover, QPushButton[flat="true"]:checked { background: @tint; color: @accent; }
        QPushButton[themeChoice="true"] { padding: 99px 8px 12px; border: 2px solid @edge; border-radius: 12px; }
        QPushButton[themeChoice="true"]:hover { border-color: @accent; }
        QPushButton[themeChoice="true"]:checked { background: @tint; color: @accent; border-color: @accent; }
        QWidget#gameBackdrop QPushButton#primary { font-size: 19px; border-radius: 12px; }
        QPushButton#primary { background: #3067d7; border-color: #3067d7; color: white; font-weight: 650; }
        QPushButton#primary:hover { background: #2055c3; }
        QPushButton#primary[tone="bad"] { background: #c44051; border-color: #c44051; }
        QPushButton:disabled, QPushButton#primary:disabled, QComboBox:disabled, QLineEdit:disabled {
            background: @bg; color: @secondary; border-color: @edge; }
        QPushButton[hasMenu="true"] { padding-right: 25px; }
        QLineEdit, QComboBox, QPlainTextEdit, QSpinBox, QDoubleSpinBox { border: 1px solid @edge; border-radius: 7px;
           background: @field; padding: 6px 10px; selection-background-color: #3067d7; selection-color: white; }
        QComboBox { padding-right: 24px; }
        QComboBox::drop-down { border: none; width: 26px; }
        QComboBox::down-arrow { image: url(:/chevron.xpm); width: 10px; height: 6px; }
        QDoubleSpinBox:disabled { background: @edge; color: @secondary; }
        QSpinBox { padding-right: 20px; }
        QSpinBox::up-button, QSpinBox::down-button { width: 18px; border: none; }
        QSpinBox::up-arrow { image: url(:/chevron-up.xpm); width: 10px; height: 6px; }
        QSpinBox::down-arrow { image: url(:/chevron.xpm); width: 10px; height: 6px; }
        QComboBox QAbstractItemView, QMenu, QToolTip { background: @surface; color: @text; border: 1px solid @edge; padding: 5px; }
        QMenu::item { padding: 7px 18px; border-radius: 5px; }
        QMenu::item:selected { background: @tint; color: @accent; }
        QPlainTextEdit#taskLog, QPlainTextEdit#launchLog { font-family: "DejaVu Sans Mono", monospace; font-size: 12px; color: @secondary; }
        QProgressBar { border: none; border-radius: 4px; background: @edge; min-height: 7px; max-height: 7px; }
        QProgressBar::chunk { background: #4381ee; border-radius: 3px; }
        QScrollBar:vertical { width: 10px; background: transparent; }
        QScrollBar::handle:vertical { background: @edge; min-height: 32px; border-radius: 4px; }
        QScrollBar::handle:vertical:hover { background: @secondary; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    )";
    css.replace("@glass", dark ? "rgba(26,34,48,214)" : "rgba(255,255,255,218)")
       .replace("@bg", bg).replace("@surface", surface).replace("@field", field).replace("@text", text)
       .replace("@secondary", secondary).replace("@edge", edge).replace("@accent", accent).replace("@tint", tint)
       .replace("@good", dark ? "#62dcb6" : "#087558").replace("@bad", dark ? "#ff95a0" : "#bf374a")
       .replace("@warn", dark ? "#f2bf73" : "#995708");
    if (css != qApp->styleSheet()) qApp->setStyleSheet(css);
    changing_ = false;
}

QIcon Theme::icon(const QString& name) {
    if (name == "brand") return QIcon(":/icons/quaybolt.png");
    QPixmap pix(72, 72);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(3, 3);
    p.setPen(QPen(QColor("#7791b5"), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (name == "tasks") {
        p.drawLine(12, 3, 12, 15);
        p.drawLine(7, 10, 12, 15);
        p.drawLine(17, 10, 12, 15);
        p.drawLine(3, 16, 3, 20);
        p.drawLine(3, 20, 21, 20);
        p.drawLine(21, 20, 21, 16);
    } else if (name == "check") {
        p.drawLine(4, 12, 10, 18);
        p.drawLine(10, 18, 21, 6);
    } else if (name == "logs") {
        p.drawRoundedRect(QRectF(4, 2.5, 16, 19), 2, 2);
        for (int y : {8, 12, 16}) p.drawLine(8, y, y == 16 ? 13 : 16, y);
    } else if (name == "folder") {
        QPainterPath folder;
        folder.moveTo(2, 8);
        folder.lineTo(2, 5);
        folder.quadTo(2, 4, 4, 4);
        folder.lineTo(9, 4);
        folder.lineTo(12, 7);
        folder.lineTo(20, 7);
        folder.quadTo(22, 7, 22, 9);
        folder.lineTo(22, 18);
        folder.quadTo(22, 20, 20, 20);
        folder.lineTo(4, 20);
        folder.quadTo(2, 20, 2, 18);
        folder.closeSubpath();
        p.drawPath(folder);
        p.drawLine(3, 10, 21, 10);
    } else if (name == "settings") {
        p.drawEllipse(QPointF(12, 12), 3, 3);
        p.drawEllipse(QPointF(12, 12), 7, 7);
        p.translate(12, 12);
        p.setPen(QPen(QColor("#7791b5"), 3, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 8; ++i) { p.drawLine(0, 7, 0, 9); p.rotate(45); }
    } else if (name == "light") {
        p.drawEllipse(QPointF(12, 12), 4, 4);
        p.translate(12, 12);
        for (int i = 0; i < 8; ++i) { p.drawLine(0, 8, 0, 10); p.rotate(45); }
    } else if (name == "dark") {
        QPainterPath moon;
        moon.moveTo(10, 3);
        moon.cubicTo(6, 11, 13, 18, 21, 14);
        moon.cubicTo(18, 25, 2, 22, 3, 11);
        moon.quadTo(4, 5, 10, 3);
        p.drawPath(moon);
    } else if (name == "system") {
        p.drawRoundedRect(QRectF(2, 4, 20, 14), 2, 2);
        p.drawLine(12, 18, 12, 21);
        p.drawLine(8, 21, 16, 21);
    }
    return QIcon(pix);
}
}
