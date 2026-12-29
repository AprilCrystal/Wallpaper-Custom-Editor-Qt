// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "layout.h"

class QPainter;
namespace wpe {
struct GuideOptions {
    bool grid = false, thirds = false, smart = true, snap = false;
    int spacing = 64;
    QJsonObject json() const;
};

struct GuideMove {
    QPointF delta;
    std::optional<double> x, y;
    QJsonObject json() const;
};

// Targets stay in unscaled, top-left scene coordinates for the entire gesture.
struct Guides {
    GuideOptions options;
    QSize scene;
    QRectF subject;
    QList<QRectF> peers;
    void prepare(const Layout &layout, scene::ObjectId selected, const QList<qint64> &group = {});
    GuideMove move(QPointF raw, double scale) const;
    void paint(QPainter &p, QRectF area, double unit, const GuideMove *drag) const;
private:
    double pitch(double scale) const;
};
} // namespace wpe
