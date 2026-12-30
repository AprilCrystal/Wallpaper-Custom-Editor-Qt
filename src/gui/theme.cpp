// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "theme.h"
#include <QPainter>
#include <QPainterPath>

namespace wpe::gui {
Theme Theme::create(bool light, bool studio)
{
    if (studio && light)
        return {"#f3f4f5", "#ffffff", "#ffffff", "#e4eaf0", "#d5d8dc", "#7b8085",
                "#16191c", "#545a62", "#142635", "#cedfec", "#356385", "#426c8b",
                "#ffffff", "#804800", "#e2e4e7", "#cacdd2", "#dadde2", "#bfc3ca"};
    if (studio)
        return {"#171819", "#202123", "#1d1e20", "#2c2e30", "#37393c", "#84898e",
                "#f0f1f2", "#b4b7bd", "#ffffff", "#324a5d", "#92bfdf", "#b0cfe5",
                "#142736", "#dfc394", "#101112", "#0b0c0d", "#404145", "#505155"};
    if (light)
        return {"#f0f0f0", "#e5e5e5", "#ffffff", "#d6e4ef", "#bababa", "#787878",
                "#171717", "#414141", "#ffffff", "#28587d", "#28587d", "#32648c",
                "#ffffff", "#744000", "#bcbcbc", "#6d6d6d", "#d6d6d6", "#bcbcbc"};
    return {"#353535", "#404040", "#292929", "#4b4b4b", "#202020", "#8e8e8e",
            "#eeeeee", "#cecece", "#ffffff", "#3d5b72", "#98c5e7", "#a5d4f6",
            "#1c2731", "#efcb8f", "#232323", "#151515", "#555555", "#6a6a6a"};
}

QIcon Theme::icon(Symbol symbol, QColor ink) const
{
    if (!ink.isValid()) ink = secondary;
    QPixmap tile(96, 96);
    tile.fill(Qt::transparent);
    tile.setDevicePixelRatio(4);
    QPainter p(&tile);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&p](int x, int y, int u, int v) { p.drawLine(x, y, u, v); };
    switch (symbol) {
    case Symbol::Brand:
        p.setBrush(selection);
        p.setPen(QPen(accent, 1.5));
        [[fallthrough]];
    case Symbol::Stack:
        p.drawPolygon(QPolygon{{2, 7}, {12, 2}, {22, 7}, {12, 12}});
        for (int i : {12, 17}) { line(2, i, 12, i + 5); line(12, i + 5, 22, i); }
        break;
    case Symbol::Image:
        p.drawRoundedRect(QRectF(2.5, 3.5, 19, 17), 3, 3);
        p.drawEllipse(QPointF(8, 9), 1.4, 1.4);
        line(3, 17, 8, 13); line(8, 13, 12, 16); line(12, 16, 17, 10); line(17, 10, 21, 14);
        break;
    case Symbol::Folder:
    case Symbol::Group:
        p.drawPolygon(QPolygon{{2, 5}, {10, 5}, {12, 8}, {22, 8}, {22, 19}, {2, 19}});
        line(3, 11, 21, 11);
        break;
    case Symbol::Export:
        line(12, 3, 12, 15); line(7, 8, 12, 3); line(12, 3, 17, 8);
        line(4, 15, 4, 20); line(4, 20, 20, 20); line(20, 20, 20, 15);
        break;
    case Symbol::Plus: line(12, 5, 12, 19); [[fallthrough]];
    case Symbol::Minus: line(5, 12, 19, 12); break;
    case Symbol::Search: p.drawEllipse(QPoint(10, 10), 6, 6); line(15, 15, 21, 21); break;
    case Symbol::Text: line(5, 5, 19, 5); line(12, 5, 12, 19); line(9, 19, 15, 19); break;
    case Symbol::Film: p.drawPolygon(QPolygon{{6, 4}, {19, 12}, {6, 20}}); break;
    case Symbol::Dot: p.drawEllipse(QPoint(12, 12), 4, 4); break;
    case Symbol::Panel:
        p.drawRoundedRect(QRectF(2, 4, 20, 16), 2, 2);
        line(9, 4, 9, 20);
        break;
    case Symbol::Info:
        p.drawEllipse(QPoint(12, 12), 9, 9);
        line(12, 11, 12, 16); line(12, 7, 12, 8);
        break;
    case Symbol::Fit:
        for (int i = 0; i < 4; ++i) {
            line(4, 4, 9, 4); line(4, 4, 4, 9);
            p.translate(12, 12); p.rotate(90); p.translate(-12, -12);
        }
        break;
    case Symbol::Check: line(4, 12, 10, 18); line(10, 18, 21, 6); break;
    case Symbol::Document:
        p.drawPolygon(QPolygon{{5, 2}, {14, 2}, {19, 7}, {19, 22}, {5, 22}});
        line(14, 2, 14, 8); line(14, 8, 19, 8); line(9, 12, 15, 12); line(9, 16, 14, 16);
        break;
    case Symbol::Memory:
        for (int y : {6, 12, 18}) {
            if (y == 6) p.drawEllipse(QPoint(12, 6), 8, 3);
            else p.drawArc(4, y - 3, 16, 6, 180 * 16, 180 * 16);
        }
        line(4, 6, 4, 18); line(20, 6, 20, 18);
        break;
    }
    p.end();
    return QIcon(tile);
}

QString Theme::sheet(qreal points, bool studio) const
{
    QString s = QStringLiteral(R"(
QWidget { color:@primary; background:@surface; font-size:@bodypt; }
QMainWindow::separator { background:@line; width:4px; }
QMainWindow::separator:hover { background:@border; }
QMenuBar, QMenu, QToolBar, QStatusBar { background:@surface; font-size:@smallpt; }
QMenuBar { border-bottom:1px solid @line; }
QMenuBar::item { padding:4px 10px; background:transparent; }
QMenu { border:1px solid @border; padding:3px; }
QMenu::item { padding:5px 28px 5px 24px; }
QMenu::separator { height:1px; background:@line; margin:4px; }
QMenuBar::item:selected, QMenu::item:selected { background:@selection; color:@accent; }
QMenu::item:disabled { color:@border; }
QToolBar { background:@raised; padding:3px 6px; border-bottom:1px solid @line; spacing:2px; }
QToolBar::separator { width:1px; margin:4px 6px; background:@line; }
QToolBar QToolButton { background:transparent; border:1px solid transparent; padding:4px 7px; font-size:@smallpt; }
QToolBar QToolButton:disabled { color:@border; }
QToolBar QToolButton:hover { background:@hover; border-color:@line; }
QStatusBar { border-top:1px solid @line; }
QStatusBar::item { border:0; }
QWidget#strip { background:@surface; border-bottom:1px solid @line; }
QWidget#zoom, QWidget#zoom QLabel, QWidget#rail { background:transparent; }
QWidget#cacheRow { border-top:1px solid @line; }
QLabel { background:transparent; }
QLabel#muted, QLabel#status, QLabel#detail, QLabel#title, QLabel#project, QLabel#layerAnchor {
  color:@secondary; font-size:@smallpt; }
QLabel#title, QLabel#project { color:@primary; }
QLabel#sep { background:@line; max-width:1px; min-height:18px; max-height:18px; }
QPushButton, QComboBox, QSpinBox, QLineEdit {
  border:1px solid transparent; border-radius:2px;
  background:transparent; min-height:25px; padding:1px 7px; font-size:@smallpt; }
QPushButton:hover, QComboBox:hover { background:@hover; }
QPushButton:disabled, QComboBox:disabled { color:@border; }
QPushButton:pressed, QPushButton:checked { background:@selection; color:@accent; }
QPushButton#minus, QPushButton#plus, QPushButton#panel { padding:0; min-width:26px; }
QPushButton#issues:enabled:!checked { color:@hint; }
QPushButton#cache { text-align:left; color:@secondary; padding:0 4px; }
QPushButton#cache:checked { color:@accent; }
QPushButton#all { text-align:left; min-height:30px; padding-left:12px; border-radius:0; font-size:@bodypt; }
QPushButton#all:checked { background:@selection; color:@accent; font-weight:500; }
QLineEdit, QSpinBox, QDoubleSpinBox, QPlainTextEdit, QComboBox { background:@control; border:1px solid @line;
  padding:1px 5px; placeholder-text-color:@secondary; }
QComboBox QAbstractItemView { selection-background-color:@selection; selection-color:@accent; }
QTabBar::tab { color:@secondary; padding:6px 10px; border:1px solid @line;
               border-top:2px solid @line; background:@control; font-size:@smallpt; }
QTabBar::tab:selected { background:@surface; color:@primary; border-bottom-color:@surface;
                       border-top-color:@action; font-weight:500; }
QDialog#particleDialog QPushButton#particleUp, QDialog#particleDialog QPushButton#particleDown {
  min-width:30px; max-width:30px; padding:1px 2px; }
QDialog#programDialog QTabWidget::pane { border:1px solid @line; }
QDialog#rigDialog QLabel#rigRamp { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,
    stop:0 #365997,stop:0.25 #369bb5,stop:0.5 #57c290,stop:0.75 #edc252,stop:1 #df5037); }
QDialog#rigDialog QDoubleSpinBox { min-height:24px; font-size:@smallpt; }
QDialog#rigDialog QScrollArea { border:0; }
QDialog#projectRecovery QLabel#recoverySource, QDialog#projectRecovery QLabel#recoveryHint {
  color:@secondary; font-size:@smallpt; }
QDialog#projectRecovery QLabel#recoveryInfo { font-size:@smallpt; }
QDialog#projectRecovery QTreeWidget { border:1px solid @line; background:@control; }
QDialog#projectRecovery QPushButton#restorePoint:enabled,
QDialog#rigDialog QPushButton#rigApply:enabled,
QDialog#programDialog QPushButton#programApply:enabled,
QDialog#programDialog QPushButton#programAdd:enabled,
QDialog#particleDialog QPushButton#particleApply:enabled,
QDialog#particleDialog QPushButton#particleAdd:enabled { background:@selection; color:@accent; border-color:@action; }
QDialog#particleDialog QLabel#particleError { color:@hint; font-size:@smallpt; }
QDialog#assetDialog QTreeView { background:@control; border:1px solid @line;
    selection-background-color:@selection; selection-color:@accent; }
QDialog#assetDialog QTreeView::item { padding:3px 5px; min-height:24px; }
QDialog#assetDialog QTreeView::item:hover { background:@hover; }
QDialog#assetDialog QTreeView::item:selected { background:@selection; color:@accent; }
QDialog#assetDialog QPushButton#restoreAsset:enabled { background:@selection; color:@accent; border-color:@action; }
QTreeWidget, QListWidget { background:@control; alternate-background-color:@surface; border:0;
                           selection-background-color:@selection; selection-color:@accent; }
QHeaderView::section { color:@secondary; background:@raised; border:0;
                       border-right:1px solid @line; border-bottom:1px solid @line; padding:3px; font-size:@smallpt; }
QTreeWidget::item { padding:2px 4px; min-height:26px; border-bottom:1px solid @line; }
QTreeWidget::item:hover { background:@hover; }
QTreeWidget::item:selected { background:@selection; color:@accent; }
QTreeWidget::item:selected:focus { border:1px dotted @accent; padding:1px 3px; }
QListWidget::item { padding:4px 10px; font-size:@smallpt; }
QDoubleSpinBox { min-height:26px; font-size:@smallpt; }
QPushButton:focus, QComboBox:focus, QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus,
QPlainTextEdit:focus, QSlider:focus { border:1px solid @action; }
QScrollBar:vertical { background:@surface; width:13px; margin:1px; }
QScrollBar::handle:vertical { background:@border; min-height:32px; margin:1px; }
QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical { height:0; }
QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical { background:transparent; }
QSlider:horizontal { background:transparent; border:1px solid transparent; padding:3px; }
QSlider::groove:horizontal { height:3px; background:@border; }
QSlider::handle:horizontal { width:8px; margin:-6px 0; background:@secondary; border:1px solid @line; }
QSlider::sub-page:horizontal { background:@action; }
QProgressBar { background:@control; height:3px; max-height:3px; border:0; }
QProgressBar::chunk { background:@action; }
QToolTip { color:@primary; background:@raised; border:1px solid @border; padding:3px; }
)");
    s += QStringLiteral(R"(
QTreeWidget#properties { font-size:@smallpt; border:0; }
QTreeWidget#properties::item { border:0; min-height:23px; }
QLabel#propertyTitle { font-weight:600; }
QLabel#hero { font-size:@headingpt; font-weight:600; }
QLabel#sample { background:@control; border:1px solid @line; }
QDialog[authoring="true"] QPushButton, QDialog#exportDialog QPushButton { min-width:66px; border:1px solid @line; background:@control; }
QDialog[authoring="true"] QPushButton:hover, QDialog#exportDialog QPushButton:hover { background:@hover; }
QDialog[authoring="true"] QPushButton:focus, QDialog#exportDialog QPushButton:focus { border-color:@action; }
QDialog#maskDialog QPushButton:checked { background:@selection; color:@accent; border-color:@action; }
QDialog#maskDialog QSpinBox, QDialog#maskDialog QComboBox { background:@control; border-color:@line; }
QPushButton#createConfirm:enabled, QDialog#exportDialog QPushButton#exportConfirm:enabled { background:@selection; color:@accent; border-color:@action; }
QListWidget#effectList::item:selected { background:@selection; color:@accent; }
QListWidget#effectList::item { min-height:23px; }
QPushButton#createConfirm:focus, QDialog#exportDialog QPushButton#exportConfirm:focus { border-color:@accent; }
QDialog#exportDialog QLabel#exportError { color:@hint; font-size:@smallpt; }
)");
    if (studio) s += QStringLiteral(R"(
QMenuBar { border:0; padding:1px 6px; }
QToolBar { background:@surface; border:0; spacing:5px; padding:10px 16px 14px 16px; }
QToolBar::separator { margin:6px 4px; }
QMainWindow::separator { width:13px; background:@surface; }
QMainWindow::separator:hover { background:@line; }
QPushButton { min-height:28px; border-radius:5px; padding:1px 10px; }
QPushButton#open, QPushButton#export { background:@raised; border:1px solid @line; }
QPushButton#open:hover, QPushButton#export:hover { background:@hover; }
QWidget#rail, QWidget#inspector { background:@control; border:1px solid @line; border-radius:8px; }
QWidget#layerInspector, QWidget#layerInspector QScrollArea, QWidget#layerInspector QWidget {
  background:@control; }
QWidget#layerInspector QDoubleSpinBox, QWidget#layerInspector QPlainTextEdit { background:@raised; }
QWidget#layerInspector QPushButton { border:1px solid @line; background:@raised; }
QWidget#layerInspector QPushButton:hover { background:@hover; }
QWidget#cacheRow { background:@raised; border-top:1px solid @line; }
QWidget#strip { background:@raised; border:1px solid @line; border-top-left-radius:7px; border-top-right-radius:7px; }
QTabBar::tab { background:@control; padding:7px 12px; border:0; border-bottom:2px solid @line; }
QTabBar::tab:selected { background:@raised; border-bottom:2px solid @action; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QPlainTextEdit { background:@raised; border-radius:5px; }
QTreeWidget::item { min-height:32px; padding:2px 6px; border:0; }
QTreeWidget::item:selected { background:@selection; }
QTreeWidget::item:selected:focus { border-left:2px solid @action; padding-left:4px; }
QPushButton#all { padding:4px 10px; border-radius:0; border-left:2px solid transparent; }
QPushButton#all:checked { border-left:2px solid @action; }
QHeaderView::section { background:@raised; border:0; padding:4px 6px; color:@secondary; }
QScrollBar:vertical { background:@control; width:9px; }
QSlider::handle:horizontal { width:12px; margin:-5px 0; border-radius:6px; }
QStatusBar { background:@raised; }
)");
    const QMap<QString, QColor> roles{{"surface", surface}, {"raised", raised}, {"control", control},
        {"hover", hover}, {"line", line}, {"border", border}, {"primary", primary}, {"secondary", secondary},
        {"accent", accent}, {"selection", selection}, {"action", action}, {"hint", hint}};
    for (auto it = roles.begin(); it != roles.end(); ++it) s.replace("@" + it.key(), it.value().name());
    return s.replace("@body", QString::number(points)).replace("@small", QString::number(qRound(points / 1.2)))
        .replace("@heading", QString::number(qRound(points * 1.44)));
}
} // namespace wpe::gui
