// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "canvas.h"
#include <QGraphicsPixmapItem>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>

namespace wpe::gui {
Canvas::Canvas(const Theme &theme) : m_checker(24, 24), m_theme(theme)
{
    setObjectName("canvas");
    setAccessibleName("预览画布");
    setScene(&m_scene);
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

void Canvas::display(const QImage &image, const QString &message)
{
    m_message = message;
    m_item->setPixmap(QPixmap::fromImage(image));
    m_scene.setSceneRect(m_item->boundingRect());
    setDragMode(image.isNull() ? NoDrag : ScrollHandDrag);
    fit();
    viewport()->update();
}

void Canvas::fit()
{
    m_fit = true;
    if (m_item->pixmap().isNull()) return;
    const auto size = m_item->boundingRect().size();
    const auto scale = qMin((viewport()->width() - 64.) / size.width(),
                            (viewport()->height() - 64.) / size.height());
    setTransform(QTransform::fromScale(qMax(.001, scale), qMax(.001, scale)));
    centerOn(m_item);
    if (zoomChanged) zoomChanged(qMax(1, qRound(transform().m11() * devicePixelRatioF() * 100)), true);
}

void Canvas::zoom(double factor, bool absolute)
{
    if (m_item->pixmap().isNull()) return;
    m_fit = false;
    const auto scale = qBound(.005, absolute ? factor : transform().m11() * factor * devicePixelRatioF(), 32.);
    setTransform(QTransform::fromScale(scale / devicePixelRatioF(), scale / devicePixelRatioF()));
    if (zoomChanged) zoomChanged(qRound(scale * 100), false);
}

void Canvas::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    if (m_fit) fit();
}

void Canvas::wheelEvent(QWheelEvent *event)
{
    zoom(std::pow(1.2, event->angleDelta().y() / 120.));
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
    p->save();
    p->resetTransform();
    if (hasFocus()) {
        p->setPen(QPen(m_theme.accent, 2));
        p->drawRect(viewport()->rect().adjusted(1, 1, -2, -2));
    }
    p->setPen(m_theme.primary);
    p->drawText(viewport()->rect().adjusted(36, 28, -36, -28),
                Qt::AlignCenter | Qt::TextWordWrap | Qt::TextWrapAnywhere, m_message);
    p->restore();
}
} // namespace wpe::gui
