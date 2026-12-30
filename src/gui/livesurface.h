// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "native/preview.h"
#include "preview/guides.h"
#include <QAbstractNativeEventFilter>
#include <QTimer>
#include <QWidget>

namespace wpe::gui {
// Isolated Windows regression only. A real host and player are aligned
// outside the virtual desktop, without focus requests or input injection.
bool showIsolatedHost(QWidget &host);

// Geometry is always in physical pixels, relative to the Qt client viewport.
// Never derive the native input position by scaling an already scaled Qt point.
struct Viewport {
    QSize scene, area;
    QRect content;
    double zoom = 1;
    void fit(QSize viewport);
    void setZoom(double factor, QPoint point);
    void pan(QPoint shift);
    void wheel(int angle, Qt::KeyboardModifiers modifiers, QPoint point, double ratio);
    QPointF map(QPointF point) const;
    QRect visible() const { return content.intersected(QRect({}, area)); }
};

class LiveSurface final : public QWidget, private QAbstractNativeEventFilter {
public:
    explicit LiveSurface(QWidget *parent = nullptr);
    ~LiveSurface() override;
    void attach(NativeTarget target, QSize scene, bool edit = false);
    void detach();
    void present(const Preview &preview);
    void setEditing(bool edit);
    void zoomTo(double factor, QPoint anchor = {-1, -1});
    void resetZoom();
    void pan(QPoint offset);
    QJsonObject state() const;
    bool direct() const;
    NativeTarget target() const;
    bool editing() const { return editMode; }
    double zoom() const { return geometry.zoom; }
    Viewport viewport() const { return geometry; }
    void restore(const Viewport &saved);
    void setSelection(const Layer *layer);
    QPolygonF handles() const;
    const QImage &currentFrame() const { return frame; }
    std::function<void(QJsonObject)> transformLayer;
    void setHitTransform(const QTransform &map);
    bool cancelGesture();
    Guides guides;
    double viewScale() const { return geometry.content.width()/devicePixelRatioF()/qMax(1,geometry.scene.width()); }
    QList<QPolygonF> extra;
    std::function<void(QPointF,bool)> pick;
    std::function<void(QPointF,QPoint)> listHits;
    std::function<void(QPointF)> moveBy;
    std::function<void(QPointF)> nudgeBy;
    std::function<void()> nudgeEnd;
    void previewShift(QPointF offset) { delta=offset; update(); }
    bool adjusting=false;
    std::function<void()> changed;
    QColor backdrop{32,35,38};

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void hideEvent(QHideEvent *) override;
    bool nativeEventFilter(const QByteArray &, void *, qintptr *) override;

private:
    struct Bridge;
    std::unique_ptr<Bridge> bridge;
    Viewport geometry;
    QTimer watch;
    QImage frame;
    qint64 timestamp = 0;
    bool editMode = false, moving = false;
    QPointF start, delta;
    std::optional<QPoint> rightDrag;
    GuideMove guideMove;
    QPolygonF selection;
    std::optional<Layer> active;
    enum class Grip { None, Scale, Rotate };
    Grip grip = Grip::None;
    QTransform hitTransform;
    Pose draft;
    Grip gripAt(QPointF physical) const;
    QJsonObject transformAt(QPointF scenePoint);
    void sync();
    void notify();
};
} // namespace wpe::gui
