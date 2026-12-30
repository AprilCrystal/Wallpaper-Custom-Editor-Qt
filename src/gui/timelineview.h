// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include "scene/timeline.h"
#include <QSet>
#include <QWidget>
#include <functional>

namespace wpe::gui {
struct TimelineRow {
    QString path,title;
    int axis=0,length=0;
    bool linked=false,relative=false,wrap=false;
    QJsonArray keys;
};

class TimelineView final : public QWidget {
public:
    using Key=QPair<int,int>; // row and integer frame
    explicit TimelineView(const Theme &theme,QWidget *parent=nullptr);
    std::function<void()> changed;
    std::function<bool(const QJsonArray &,double,QSet<Key>)> edit;
    std::function<void(const QString &)> message;

    void display(qint64 layer,const QList<TimelineRow> &rows,int row,double frame,bool fit);
    const TimelineRow &row(int i) const { return lines.at(i); }
    int currentRow() const { return active; }
    const TimelineRow &current() const { return lines.at(active); }
    QJsonObject currentKey() const;
    const QSet<Key> &selection() const { return selected; }
    void restoreSelection(const QSet<Key> &keys);
    double time() const { return cursorFrame; }
    double value() const;
    void seek(double position,bool reveal=true);
    void previous(int direction);
    void fit();
    void magnify(double factor,double x=-1);
    void removeSelection();
    void copySelection();
    void pasteSelection();
    void nudge(int frames);
    void setSnap(bool enabled) { snapping=enabled; }
    void setLocked(bool on) { locked=on; }
    QPointF keyPosition(int row,int frame,bool curve=false) const;
    QPointF handlePosition(int frame,bool front) const;
    bool hasClipboard() const { return !clipboard.isEmpty(); }
    void setCurveVisible(bool on);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    enum Gesture { None, Scrub, Pan, Box, KeyDrag, Handle };
    enum { Header=32, Row=29, Legend=156, Gap=12, Divider=29 };
    int plotStart() const { return Legend+Gap; }
    double plotWidth() const;
    int splitY() const;
    int rowY(int i) const;
    int maxScroll() const;
    int rowAt(double y) const;
    QRectF graph() const;
    double toX(double f) const;
    double toFrame(double x) const;
    double toY(double n) const;
    double fromY(double y) const;
    int frameAt(double x,bool snap=false) const;
    QJsonObject find(int row,double frame) const;
    int neighbor(int f,int direction) const;
    QPointF handle(const QJsonObject &key,bool front) const;
    void bounds();
    void reveal();
    void clamp();
    void finish();
    void notify();
    void moveSelection(const QSet<Key> &which,int by,const QString &op,std::optional<double> value={});
    bool send(const QJsonArray &ops);
    void paintCurve(QPainter &p);
    QColor ink(int part) const;
    void diamond(QPainter &p,QPointF at,int row,int f,bool ghost=false) const;
    void updateHandle(const QPointF &pos);

    Theme t;
    qint64 id=-1;
    QList<TimelineRow> lines;
    int active=-1,scroll=0,end=60;
    double scale=1,first=0,cursorFrame=0,low=0,high=1;
    bool autoFit=true,snapping=true,locked=false,curveVisible=true;
    QSet<Key> selected,original;
    QMap<Key,QJsonObject> clipboard;
    QPointF start,mouse;
    int baseFrame=0,offset=0,initialScroll=0;
    double initialTime=0,draggedValue=0;
    Gesture gesture=None;
    bool outgoing=false,changeValue=false;
    QJsonObject handleEdit;
};
} // namespace wpe::gui
