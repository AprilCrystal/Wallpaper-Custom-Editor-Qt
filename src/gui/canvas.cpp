// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "canvas.h"
#include <QGraphicsPixmapItem>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>
#include <QtMath>
#include <QScrollBar>
#include <utility>

namespace wpe::gui {
Canvas::Canvas(const Theme &theme) : m_checker(24, 24), m_theme(theme)
{
    setObjectName("canvas");
    setAccessibleName("场景编辑画布");
    setScene(&m_scene);
    setMouseTracking(true);
    setFrameStyle(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setAcceptDrops(false);
    viewport()->setAcceptDrops(false);
    m_item = m_scene.addPixmap({});
    m_item->setShapeMode(QGraphicsPixmapItem::BoundingRectShape);
    m_item->setTransformationMode(Qt::SmoothTransformation);
    setLook(theme);
}

void Canvas::setLook(const Theme &theme)
{
    m_theme = theme;
    m_checker.fill(theme.tileA);
    QPainter tiles(&m_checker);
    tiles.fillRect(0, 0, 12, 12, theme.tileB);
    tiles.fillRect(12, 12, 12, 12, theme.tileB);
    viewport()->update();
}

void Canvas::display(const QImage &image, const QString &message, bool keepZoom)
{
    m_message = message;
    m_item->setPixmap(QPixmap::fromImage(image));
    m_scene.setSceneRect(m_item->boundingRect());
    if (!keepZoom || m_fit) fit();
    viewport()->update();
}

void Canvas::setLayers(Layout layout, scene::ObjectId id)
{
    current = std::move(layout);
    guides.scene = current.size;
    selected = id;
    gesture = Gesture::None;
    pending = {};
    m_item->show();
    viewport()->unsetCursor();
    viewport()->update();
}

void Canvas::select(scene::ObjectId id)
{
    if (id != selected) cancel();
    selected = id;
    viewport()->update();
}

const Layer *Canvas::selection() const
{
    return selected && current.index.contains(*selected) ? &current.at(*selected) : nullptr;
}

QPolygonF Canvas::handles() const
{
    const auto *l = selection();
    if (group.size()>1 || !l || l->locked || l->rect.isEmpty() || !l->visible || !l->world.isInvertible()) return {};
    const auto matrix = l->imageMatrix() * viewportTransform();
    auto points = matrix.map(QPolygonF(l->rect)).mid(0, 4);
    const auto middle = (points.at(0) + points.at(1)) / 2;
    auto axis = QLineF(matrix.map(l->rect.center()), middle);
    if (axis.length() < .01) return {};
    axis.setLength(axis.length() + 24);
    points.append(middle);
    points.append(axis.p2());
    return points;
}

Canvas::Gesture Canvas::handleAt(QPointF pos) const
{
    const auto h = handles();
    if (!h.isEmpty()) {
        if (QLineF(pos, h.at(5)).length() <= 9) return Gesture::Rotate;
        for (int i = 0; i < 4; ++i)
            if (QLineF(pos, h.at(i)).length() <= 9) return Gesture::Scale;
    }
    return Gesture::None;
}

void Canvas::mousePressEvent(QMouseEvent *e)
{
    if (locked || m_item->pixmap().isNull() || gesture != Gesture::None) return;
    const bool pan = e->button() == Qt::RightButton || e->button() == Qt::MiddleButton || e->modifiers().testFlag(Qt::AltModifier);
    if (!pan && e->button() != Qt::LeftButton) return;
    if (e->button()==Qt::LeftButton && e->modifiers()==Qt::ShiftModifier && listHits) {
        listHits(viewportTransform().inverted().map(e->position()),e->globalPosition().toPoint());
        return;
    }
    pressed = e->button();
    setFocus(Qt::MouseFocusReason);
    start = e->position();
    const bool toggle = e->modifiers().testFlag(Qt::ControlModifier);
    gesture = pan ? Gesture::Pan : toggle ? Gesture::None : handleAt(start);
    if (gesture == Gesture::None) {
        auto hit = current.pick(viewportTransform().inverted().map(start));
        if (!toggle) hit=current.selectedGroup(hit,selected);
        if (picked && !current.layers.isEmpty()) picked(hit,toggle);
        if (toggle) return;
        if (selected != hit) return;
        gesture = hit ? Gesture::Move : Gesture::Pan;
    }
    if (gesture == Gesture::Pan) {
        viewport()->setCursor(Qt::ClosedHandCursor);
        return;
    }
    const auto *layer = selection();
    if (!layer || !layer->parent.isInvertible()) { gesture = Gesture::None; return; }
    if (gesture == Gesture::Move) {
        guides.prepare(current,selected,group);
        origins.clear();
        if (group.size()>1) {
            for (auto id : current.moveRoots(group)) {
                const auto &member = current.at(id);
                if (!member.parent.isInvertible()) { gesture = Gesture::None; return; }
                origins.insert(id,member.pose);
            }
        }
        guideMove = {};
    }
    initial = layer->pose;
    anchor = viewportTransform().map(layer->anchor());
    viewport()->setCursor(gesture == Gesture::Move ? Qt::SizeAllCursor :
                          gesture == Gesture::Rotate ? Qt::CrossCursor : Qt::SizeFDiagCursor);
}

void Canvas::previewGesture(QPointF pos)
{
    if (!selected || gesture == Gesture::None || gesture == Gesture::Pan) return;
    auto &layer = current.layers[current.index.value(*selected)];
    const auto relative = [&](QPointF v) { return layer.localDelta(v / transform().m11()); };
    auto pose = initial;
    if (gesture==Gesture::Move)
        for (auto it=origins.cbegin();it!=origins.cend();++it)
            current.layers[current.index.value(it.key())].pose=it.value();
    pending = {};
    guideMove = {};
    if (pos != start) {
        if (gesture == Gesture::Move) {
            guideMove = guides.move((pos-start)/transform().m11(),transform().m11());
            const auto delta = guideMove.delta;
            if (origins.isEmpty()) pose.origin += layer.localDelta(delta);
            else for (auto id : origins.keys()) {
                auto &member = current.layers[current.index.value(id)];
                member.pose.origin += member.localDelta(delta);
            }
            if (!delta.isNull()) pending = {{"dx", delta.x()}, {"dy", delta.y()}};
        } else {
            const QPointF a = relative(start - anchor), b = relative(pos - anchor);
            if (gesture == Gesture::Scale) {
                const double factor = qBound(.001, std::hypot(b.x(), b.y()) /
                                            qMax(.001, std::hypot(a.x(), a.y())), 1000.);
                pose.sx *= factor;
                pose.sy *= factor;
                pending = {{"scaleX", pose.sx}, {"scaleY", pose.sy}};
            } else {
                pose.rotation += qRadiansToDegrees(std::atan2(a.x()*b.y() - a.y()*b.x(),
                                                               QPointF::dotProduct(a,b)));
                pending = {{"rotation", pose.rotation}};
            }
        }
    }
    if (gesture!=Gesture::Move || origins.isEmpty()) layer.pose = pose;
    current.update();
    m_item->setVisible(pending.isEmpty());
    if (live) live(layer);
    viewport()->update();
}

void Canvas::mouseMoveEvent(QMouseEvent *e)
{
    if (locked) return;
    const auto pos = e->position();
    if (gesture == Gesture::Pan) {
        pan((pos-start).toPoint());
        start = pos;
    } else if (gesture != Gesture::None) {
        previewGesture(pos);
    } else {
        const auto handle = handleAt(pos);
        viewport()->setCursor(handle == Gesture::Rotate ? Qt::CrossCursor :
                              handle == Gesture::Scale ? Qt::SizeFDiagCursor :
                              current.pick(viewportTransform().inverted().map(pos)) ? Qt::SizeAllCursor :
                              Qt::ArrowCursor);
    }
}

void Canvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (locked || gesture == Gesture::None || e->button() != pressed) return;
    if (gesture != Gesture::Pan) previewGesture(e->position());
    const bool pickedLayer = gesture == Gesture::Move;
    gesture = Gesture::None;
    viewport()->unsetCursor();
    if (pickedLayer && selected && finishedPicking) finishedPicking();
    const auto changes = std::exchange(pending, QJsonObject{});
    if (selected && !changes.isEmpty() && edited) edited(*selected, changes);
}

bool Canvas::cancel()
{
    if (gesture == Gesture::None) return false;
    if (gesture != Gesture::Pan) previewGesture(start);
    gesture = Gesture::None;
    viewport()->unsetCursor();
    return true;
}

void Canvas::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && cancel()) return;
    if (!locked && selection() && !selection()->locked && gesture == Gesture::None && edited) {
        const int step = e->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1;
        const int dx = (e->key() == Qt::Key_Right) - (e->key() == Qt::Key_Left);
        const int dy = (e->key() == Qt::Key_Down) - (e->key() == Qt::Key_Up);
        if (dx || dy) {
            edited(*selected, {{"dx",dx * step},{"dy",dy * step}});
            return;
        }
    }
    QGraphicsView::keyPressEvent(e);
}

void Canvas::fit()
{
    m_fit = true;
    if (m_item->pixmap().isNull()) return;
    const auto size = m_item->boundingRect().size();
    const auto scale = qMin((viewport()->width() - 64.) / size.width(),
                            (viewport()->height() - 64.) / size.height());
    setTransform(QTransform::fromScale(qMax(.001, scale), qMax(.001, scale)));
    extendScene();
    centerOn(m_item);
    if (zoomChanged) zoomChanged(qMax(1, qRound(transform().m11() * devicePixelRatioF() * 100)), true);
}

void Canvas::zoom(double factor, bool absolute)
{
    if (m_item->pixmap().isNull()) return;
    m_fit = false;
    const auto scale = qBound(.005, absolute ? factor : transform().m11() * factor * devicePixelRatioF(), 32.);
    setTransform(QTransform::fromScale(scale / devicePixelRatioF(), scale / devicePixelRatioF()));
    extendScene();
    if (zoomChanged) zoomChanged(qRound(scale * 100), false);
}

void Canvas::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    if (m_fit) fit();
}

void Canvas::extendScene()
{
    const double margin = qMax(viewport()->width(),viewport()->height()) / transform().m11();
    setSceneRect(m_item->boundingRect().adjusted(-margin,-margin,margin,margin));
}

void Canvas::pan(QPoint delta)
{
    if (m_item->pixmap().isNull() || delta.isNull()) return;
    m_fit=false;
    const auto box=viewportTransform().mapRect(m_item->boundingRect());
    auto slide=[](QScrollBar *bar,int amount,double start,double length,int view) {
        const double edge=std::min({32.,length/2.,view/2.});
        const int offset=qRound(qBound(edge-start-length,double(amount),view-edge-start));
        bar->setValue(bar->value()-offset);
    };
    slide(horizontalScrollBar(),delta.x(),box.x(),box.width(),viewport()->width());
    slide(verticalScrollBar(),delta.y(),box.y(),box.height(),viewport()->height());
    if (zoomChanged) zoomChanged(qRound(transform().m11()*devicePixelRatioF()*100),false);
}

void Canvas::wheelEvent(QWheelEvent *event)
{
    if (gesture != Gesture::None) return;
    const auto mods=event->modifiers();
    const auto angle=event->angleDelta();
    if (mods.testFlag(Qt::ControlModifier)) {
        const auto point=event->position();
        const auto fixed=viewportTransform().inverted().map(point);
        zoom(std::pow(1.2,angle.y()/120.));
        pan((point-viewportTransform().map(fixed)).toPoint());
    } else {
        QPoint shift=event->pixelDelta();
        if (shift.isNull()) shift=(QPointF(angle)*.4).toPoint();
        if (mods.testFlag(Qt::AltModifier) && shift.y()) shift={shift.y(),0};
        pan(shift);
    }
    event->accept();
}

void Canvas::drawBackground(QPainter *p, const QRectF &)
{
    const auto image = p->worldTransform().mapRect(m_item->boundingRect());
    p->save();
    p->resetTransform();
    p->fillRect(viewport()->rect(), m_theme.backdrop);
    if (!image.isEmpty()) {
        p->setPen(m_theme.grid);
        p->drawRect(image.adjusted(-1, -1, 0, 0));
        p->fillRect(image, QBrush(m_checker));
    }
    p->restore();
}

void Canvas::drawForeground(QPainter *p, const QRectF &)
{
    if (!m_item->isVisible()) {
        // Draw each cached layer through its current hierarchy, including children
        // of a dragged group. The worker replaces this with the native render.
        p->save();
        const auto view = p->worldTransform();
        const QRectF frame(QPointF(), current.size);
        p->setClipRect(frame);
        p->fillRect(frame, QColor::fromRgba(current.background));
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        for (const auto &layer : std::as_const(current.layers)) {
            if (!layer.visible || layer.opacity <= 0 || layer.proxy.isNull()) continue;
            p->setWorldTransform(layer.imageMatrix() * view);
            p->setCompositionMode(layer.composition());
            p->setOpacity(layer.opacity);
            p->drawImage(layer.rect, layer.proxy);
        }
        p->restore();
    }
    p->save();
    p->resetTransform();
    guides.paint(*p,viewportTransform().mapRect(QRectF(QPointF(),current.size)),1,
                 gesture==Gesture::Move ? &guideMove : nullptr);
    if (group.size()>1) {
        p->setBrush(Qt::NoBrush);
        for (auto id : group) if (current.index.contains(id)) {
            const auto &member=current.at(id);
            p->setPen(QPen(QColor(28,45,62,200),3));
            const auto poly=(member.imageMatrix()*viewportTransform()).map(QPolygonF(member.rect));
            p->drawPolygon(poly);
            p->setPen(QPen(QColor("#9ad1ff"),1.5));
            p->drawPolygon(poly);
        }
    }
    const auto points = handles();
    if (!points.isEmpty()) {
        p->setRenderHint(QPainter::Antialiasing);
        const auto color = QColor("#326eae");
        for (const auto &pen : {QPen(QColor(255,255,255,215), 3), QPen(color, 1.5)}) {
            p->setPen(pen);
            p->drawPolygon(points.constData(), 4);
            p->drawLine(points.at(4), points.at(5));
        }
        p->setBrush(Qt::white);
        for (int i=0; i<4; ++i) p->drawRect(QRectF(points.at(i) - QPointF(4,4), QSizeF(8,8)));
        p->drawEllipse(points.at(5), 5, 5);
        p->drawEllipse(viewportTransform().map(selection()->anchor()), 3, 3);
    }
    if (hasFocus()) {
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(m_theme.accent, 2));
        p->drawRect(viewport()->rect().adjusted(1, 1, -2, -2));
    }
    p->setPen(m_theme.primary);
    p->drawText(viewport()->rect().adjusted(36, 28, -36, -28),
                Qt::AlignCenter | Qt::TextWordWrap | Qt::TextWrapAnywhere, m_message);
    p->restore();
}
} // namespace wpe::gui
