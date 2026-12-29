// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "theme.h"
#include <QPainter>
#include <QPainterPath>

namespace wpe::gui {
Theme Theme::create(bool light)
{
    if (light)
        return {"#ffffff", "#f6f7fa", "#eef0f6", "#e4e7f0", "#dfe1eb", "#83899c",
                "#1c2234", "#515970", "#5045bd", "#eceaff", "#5345c8", "#4237b2",
                "#ffffff", "#8a4f00", "#e3e5ec", "#c9cedb", "#babfcc", "#d6dae4"};
    return {"#1b1c22", "#22232b", "#2a2c36", "#353745", "#363843", "#727688",
            "#f2f2f8", "#b2b5c6", "#bcb6ff", "#353351", "#b9b3ff", "#d1cdff",
            "#211b4a", "#f6c884", "#111216", "#25262e", "#30313c", "#424551"};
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
        p.setPen(Qt::NoPen);
        p.setBrush(action);
        p.drawRoundedRect(QRectF(0, 0, 24, 24), 6, 6);
        p.setBrush(onAction);
        p.drawPolygon(QPolygonF{{3, 16}, {8, 7}, {11, 12}, {14, 7}, {20, 17}, {4, 17}});
        p.setBrush(action);
        p.drawPolygon(QPolygonF{{8, 7}, {11, 12}, {10, 14}});
        p.setBrush(onAction);
        p.drawEllipse(QPointF(18.6, 6.4), 1.65, 1.65);
        break;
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

QString Theme::sheet(qreal points) const
{
    QString s = QStringLiteral(R"(
QWidget { color:@primary; background:@surface; font-size:@bodypt; }
QWidget#top { border-bottom:1px solid @line; }
QWidget#rail { border-right:1px solid @line; }
QWidget#bottom { border-top:1px solid @line; }
QWidget#strip { background:@raised; border-bottom:1px solid @line; }
QWidget#zoom, QWidget#zoom QLabel { background:transparent; }
QWidget#cacheRow { border-top:1px solid @line; }
QLabel { background:transparent; }
QLabel#muted, QLabel#status, QLabel#detail { color:@secondary; font-size:@smallpt; }
QLabel#brand { font-weight:650; font-size:@largept; letter-spacing:1px; }
QLabel#title, QLabel#project { font-weight:500; }
QLabel#headline { font-size:@largept; font-weight:500; }
QLabel#sep { background:@line; max-width:1px; min-height:22px; max-height:22px; }
QLabel#notice { color:@hint; }
QPushButton, QComboBox, QLineEdit, QSpinBox { border:1px solid transparent; border-radius:7px;
  background:@control; min-height:32px; padding:1px 12px; }
QPushButton:hover, QComboBox:hover { background:@hover; }
QPushButton:pressed { background:@selection; }
QPushButton:disabled, QComboBox:disabled { color:@secondary; background:@control; }
QPushButton#export:enabled, QPushButton#begin { color:@onAction; background:@action; font-weight:500; }
QPushButton#export:hover:enabled, QPushButton#begin:hover { background:@actionHover; }
QPushButton#begin { padding:5px 26px; min-height:36px; border-radius:9px; }
QPushButton#quiet, QPushButton#issues, QPushButton#cache, QPushButton#panel,
QPushButton#minus, QPushButton#plus, QPushButton#actual {
  color:@primary; background:transparent; padding:0 6px; }
QPushButton#minus, QPushButton#plus, QPushButton#panel { padding:0; min-width:32px; }
QPushButton#cache { text-align:left; font-size:@smallpt; color:@secondary; }
QPushButton#issues { color:@hint; font-size:@smallpt; }
QPushButton#issues:disabled { color:@secondary; }
QPushButton#quiet:hover, QPushButton#issues:hover, QPushButton#cache:hover, QPushButton#panel:hover,
QPushButton#minus:hover, QPushButton#plus:hover, QPushButton#actual:hover { background:@hover; }
QPushButton#issues:checked, QPushButton#cache:checked { color:@accent; background:@selection; }
QPushButton#all { text-align:left; min-height:50px; padding-left:8px; border-radius:9px; }
QPushButton#all:checked { background:@selection; color:@accent; font-weight:500; border-color:@accent; }
QPushButton#fit:checked { background:@selection; color:@accent; }
QPushButton#fit { padding:0 8px; }
QLineEdit { background:@raised; border:1px solid @border; min-height:34px; padding:1px 6px;
            placeholder-text-color:@secondary; }
QTabBar::tab { background:@control; color:@secondary; padding:7px 0; border:1px solid transparent; }
QTabBar::tab:first { border-top-left-radius:7px; border-bottom-left-radius:7px; }
QTabBar::tab:last { border-top-right-radius:7px; border-bottom-right-radius:7px; }
QTabBar::tab:selected { color:@primary; background:@hover; border-color:@border; font-weight:500; }
QTreeWidget, QListWidget { border:0; selection-background-color:@selection; }
QTreeWidget::item { padding:5px 3px; min-height:26px; border-radius:5px; }
QTreeWidget::item:hover { background:@control; }
QTreeWidget::item:selected { background:@selection; color:@accent; font-weight:500; }
QTreeWidget::item:selected:focus { border:1px solid @accent; padding:4px 2px; }
QListWidget { background:@raised; border-top:1px solid @line; }
QListWidget::item { padding:6px 14px; color:@primary; }
QComboBox { min-height:28px; padding:0 6px; font-size:@smallpt; }
QPushButton#quiet { font-size:@smallpt; }
QComboBox QAbstractItemView { selection-background-color:@selection; }
QPushButton:focus, QComboBox:focus, QLineEdit:focus, QSpinBox:focus { border:1px solid @accent; }
QPushButton#begin:focus, QPushButton#export:focus { border:2px solid @onAction; }
QScrollBar:vertical { background:transparent; width:12px; margin:2px; }
QScrollBar::handle:vertical { background:@border; border-radius:4px; min-height:32px; }
QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical { height:0; }
QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical { background:transparent; }
QProgressBar { background:@control; height:4px; max-height:4px; border-radius:2px; border:0; }
QProgressBar::chunk { background:@accent; border-radius:2px; }
QToolTip { color:@primary; background:@raised; border:1px solid @border; padding:5px; }
)");
    const QMap<QString, QColor> roles{{"surface", surface}, {"raised", raised}, {"control", control},
        {"hover", hover}, {"line", line}, {"border", border}, {"primary", primary}, {"secondary", secondary},
        {"accent", accent}, {"selection", selection}, {"actionHover", actionHover}, {"action", action},
        {"onAction", onAction}, {"hint", hint}};
    s.replace("@actionHover", actionHover.name());
    for (auto it = roles.begin(); it != roles.end(); ++it) s.replace("@" + it.key(), it.value().name());
    return s.replace("@body", QString::number(points))
            .replace("@small", QString::number(qRound(points / 1.2)))
            .replace("@large", QString::number(qRound(points * 1.2)));
}
} // namespace wpe::gui
