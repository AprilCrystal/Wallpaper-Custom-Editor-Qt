// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include <QPainter>
#include <QPainterPath>

namespace wpe::gui {
// Decorative stack of editable planes on the empty start screen.
inline QPixmap welcomeArt(const Theme &t)
{
    QPixmap art(1080, 564);
    art.setDevicePixelRatio(3);
    art.fill(Qt::transparent);
    QPainter p(&art);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(180, 94);
    p.setPen(Qt::NoPen);
    for (int level = 2; level >= 0; --level) {
        p.save();
        p.translate((level - 1) * 28, level * 7 - 8);
        p.rotate((1 - level) * 8);
        const QRectF board(-100, -58, 200, 116);
        QPainterPath clip;
        clip.addRoundedRect(board, 10, 10);
        p.setClipPath(clip);
        p.fillRect(board, level == 2 ? t.accent : t.selection);
        if (level == 0) {
            QLinearGradient sky(0, -58, 0, 58);
            sky.setColorAt(0, QColor("#544cb1"));
            sky.setColorAt(.65, QColor("#e992af"));
            sky.setColorAt(1, QColor("#ffbd86"));
            p.fillRect(board, sky);
            p.setBrush(QColor("#ffefc3"));
            p.drawEllipse(QPoint(38, -9), 24, 24);
            p.setBrush(QColor("#7561b0"));
            p.drawPolygon(QPolygon{{-100, 18}, {-35, -19}, {-6, 8}, {14, -1}, {45, 19},
                                   {90, -8}, {101, 3}, {101, 60}, {-100, 60}});
            p.setBrush(QColor("#393972"));
            p.drawPolygon(QPolygon{{-100, -9}, {-44, 25}, {-14, 10}, {33, 34}, {100, 5},
                                   {100, 60}, {-100, 60}});
            p.setBrush(QColor("#232445"));
            p.drawPolygon(QPolygon{{-100, 17}, {-23, 40}, {10, 49}, {100, 19}, {100, 60}, {-100, 60}});
            p.setBrush(Qt::white);
            for (QPoint pt : {QPoint(-76,-30), QPoint(-49,-40), QPoint(7,-34), QPoint(74,-18)})
                p.drawEllipse(pt, 1, 1);
        }
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(level == 0 ? t.primary : t.border, 1.2));
        p.drawPath(clip);
        p.restore();
    }
    return art;
}
} // namespace wpe::gui
