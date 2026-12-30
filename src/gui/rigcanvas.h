// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include "scene/rig.h"
#include "preview/preview.h"
#include <QWidget>
#include <functional>

namespace wpe::gui {

// The pose sheet is an editing aid. It never replaces a frame from the player.
Preview rigPreview(const scene::rig::Draft &draft,const QImage &texture,const QJsonObject &args);

class RigCanvas final : public QWidget {
public:
    enum Mode { Bind, Mesh, Paint, Frame, Play };
    RigCanvas(const scene::rig::Draft &draft,const QImage &texture,const Theme &theme);
    std::function<void(int)> chooseBone,chooseVertex;
    // The setup dialog rebinds a grid as its joints move. Existing puppets
    // use the ordinary bind operation and keep their authored weights.
    std::function<void(QPointF)> place;
    std::function<scene::rig::Draft(const QJsonObject &)> arrange;
    std::function<void(const QJsonObject &)> change;
    std::function<void(const QString &)> report;
    Mode mode=Bind;
    int bone=0,vertex=0,clip=-1,frame=0;
    double radius=32,strength=.35;
    bool lines=true,surface=true,joints=true,follow=true,tint=false;
    void fit();
    void refresh();
    void nudge(QPointF delta);
    QPointF jointPoint(int index) const;
    QPointF vertexPoint(int index) const;
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
private:
    void cancel();
    void render();
    QJsonObject transform(QPointF delta) const;
    bool moving() const { return dragging || drawing || panning; }
    const scene::rig::Draft &current;
    const Theme colors;
    const QImage image;
    QImage cache;
    QTransform view;
    QPointF anchor,pan,down,mouse,oldPan;
    qreal scale=1,zoom=1;
    QList<QPointF> stroke;
    QVector<QPointF> jointPoints,vertexPoints;
    bool dragging=false,drawing=false,panning=false,inside=false;
};
} // namespace wpe::gui
