// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "layout.h"

namespace wpe::composite {
// Static assist only. Native playback always uses the unchanged engine surface.
bool custom(int mode);
bool draw(QImage &target, const Layer &layer, const QTransform &view, const QRectF &rect, const QImage &source);
bool drag(QPainter &painter, const Layout &layout, const QRectF &viewport);
} // namespace wpe::composite
