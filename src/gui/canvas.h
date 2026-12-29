// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QGraphicsView>
#include "theme.h"
#include <functional>

namespace wpe::gui {
class Canvas final : public QGraphicsView {
public:
    explicit Canvas(const Theme &theme);
    void setLook(const Theme &theme);
    void display(const QImage &image, const QString &message = {});
    void fit();
    void zoom(double factor, bool absolute = false);
    std::function<void(int, bool)> zoomChanged;

protected:
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void drawBackground(QPainter *, const QRectF &) override;
    void drawForeground(QPainter *, const QRectF &) override;

private:
    QGraphicsScene m_scene;
    QGraphicsPixmapItem *m_item;
    bool m_fit = true;
    QString m_message;
    QPixmap m_checker;
    Theme m_theme;
};
} // namespace wpe::gui
