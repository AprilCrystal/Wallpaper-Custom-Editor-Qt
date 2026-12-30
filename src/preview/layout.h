// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/document.h"
#include <QImage>
#include <QPainter>
#include <QTransform>
#include <QPolygonF>

namespace wpe {
struct Pose {
    QPointF origin;
    double sx = 1, sy = 1, rotation = 0, opacity = 1;
    bool visible = true;
    QTransform matrix() const;
    QJsonObject updated(const QJsonObject &obj, const QJsonObject &args) const;
};

struct Layer {
    qint64 id = 0;
    QJsonObject object;
    Pose pose;
    QTransform parent, world;
    QRectF rect;
    double opacity = 1;
    bool visible = true, locked = false, moving = false, dynamicShape = false;
    QImage proxy;
    QSize nativeSize;
    QByteArray mask;
    QPointF anchor() const { return world.map(QPointF()); }
    bool isText() const;
    int blendMode() const;
    bool ignoresOpacity() const;
    bool drawn() const { return visible && (opacity>0 || ignoresOpacity()); }
    QTransform imageMatrix() const;
    QPainter::CompositionMode composition() const;
    QPointF localDelta(QPointF canvasDelta) const;
    QJsonObject state() const;
    bool hit(QPointF point) const;
};

// World matrices map local Y-up coordinates into native Y-down canvas pixels.
// Image matrices additionally flip the local image axis for upright pixels.
struct LivePick {
    scene::ObjectId id;
    QPointF offset;
    bool matched=false, projected=false, boundsOnly=false;
    double agreement=0;
    int occluded=0;
    QTransform correction; // Stored scene to the displayed scene, only for this pick.
    QJsonObject json() const;
};

struct Layout;
struct HitList {
    LivePick primary;
    QList<LivePick> candidates;
    bool limited=false;
    LivePick choose(qint64 id) const;
    QJsonObject json(const Layout &layout) const;
};

struct Layout {
    static Layout from(const QJsonObject &root);
    static Layout from(const scene::Document &doc) { return from(doc.get({}, "").toObject()); }
    QSize size;
    QList<Layer> layers;
    QHash<qint64, int> index;
    QList<int> hierarchy;
    QTransform view; // Read-only projected view. Identity for ordinary editing.
    QRgb background = 0;
    qsizetype maskBytes = 0;
    const Layer &at(qint64 id) const;
    void update();
    // Reuse cached static pixels only when every non-effect field and
    // whether each layer carries effects are unchanged. Caller checks assets.
    bool refreshEffects(QJsonObject before,QJsonObject after);
    void includeGroupBounds();
    scene::ObjectId selectedGroup(scene::ObjectId hit, scene::ObjectId selected) const;
    QList<qint64> moveRoots(const QList<qint64> &ids) const;
    void cacheImage(qint64 id, const QImage &image);
    scene::ObjectId pick(QPointF point) const;
    HitList hits(QPointF point,const QImage &frame={},const Layout *defaults=nullptr) const;
};
QJsonValue plain(QJsonValue v);
QRectF layerBounds(const QJsonObject &obj, QSize native);
void moveLayers(scene::Document &doc, const QList<qint64> &ids, QPointF delta);
QJsonObject editLayer(scene::Document &doc, qint64 id, const QJsonObject &args);
} // namespace wpe
