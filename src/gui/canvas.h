// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QGraphicsView>
#include "theme.h"
#include "preview/guides.h"
#include <functional>

namespace wpe::gui {
class Canvas final : public QGraphicsView {
public:
    explicit Canvas(const Theme &theme);
    void setLook(const Theme &theme);
    void display(const QImage &image, const QString &message = {}, bool keepZoom = false);
    void setLayers(Layout layout, scene::ObjectId selected);
    void select(scene::ObjectId id);
    const Layer *selection() const;
    scene::ObjectId pick(QPointF point) const { return current.pick(point); }
    bool cancel();
    Guides guides;
    const Layout &sceneLayout() const { return current; }
    bool locked = false;
    QList<qint64> group;
    void pan(QPoint delta);
    std::function<void(scene::ObjectId,bool)> picked;
    std::function<void(QPointF,QPoint)> listHits;
    std::function<void()> finishedPicking;
    std::function<void(const Layer &)> live;
    std::function<void(qint64, const QJsonObject &)> edited;
    void fit();
    void zoom(double factor, bool absolute = false);
    std::function<void(int, bool)> zoomChanged;

protected:
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void drawBackground(QPainter *, const QRectF &) override;
    void drawForeground(QPainter *, const QRectF &) override;

private:
    enum class Gesture { None, Pan, Move, Scale, Rotate };
    QPolygonF handles() const;
    Gesture handleAt(QPointF pos) const;
    void previewGesture(QPointF pos);
    Layout current;
    scene::ObjectId selected;
    Gesture gesture = Gesture::None;
    Qt::MouseButton pressed = Qt::NoButton;
    QPointF start, anchor;
    Pose initial;
    QMap<qint64,Pose> origins;
    void extendScene();
    GuideMove guideMove;
    QJsonObject pending;
    QGraphicsScene m_scene;
    QGraphicsPixmapItem *m_item;
    bool m_fit = true;
    QString m_message;
    QPixmap m_checker;
    Theme m_theme;
};
} // namespace wpe::gui
