// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "guides.h"
#include <QPainter>
#include <QSet>
#include <array>
#include <cmath>

namespace wpe {
QJsonObject GuideOptions::json() const
{
    return {{"grid",grid},{"thirds",thirds},{"smart",smart},{"snap",snap},{"spacing",spacing}};
}

QJsonObject GuideMove::json() const
{
    QJsonObject result{{"dx",delta.x()},{"dy",delta.y()}};
    if (x) result.insert("vertical",*x);
    if (y) result.insert("horizontal",*y);
    return result;
}

void Guides::prepare(const Layout &layout, scene::ObjectId selected, const QList<qint64> &group)
{
    scene = layout.size;
    peers.clear();
    subject = {};
    if (!selected || !layout.index.contains(*selected)) return;
    QSet<qint64> chosen(group.begin(),group.end());
    chosen.insert(*selected);
    // A computed group bound depends on its children. Never snap a child
    // against a bounding box that will move with it.
    QSet<qint64> ancestors;
    for (auto id : chosen) {
        while (layout.index.contains(id)) {
            id=layout.at(id).object.value("parent").toInteger(-1);
            if (id<0 || ancestors.contains(id)) break;
            ancestors.insert(id);
        }
    }
    auto moving = chosen;
    for (const auto i : layout.hierarchy) {
        const auto &layer = layout.layers[i];
        const QRectF bounds = layer.imageMatrix().mapRect(layer.rect);
        if (chosen.contains(layer.id)) subject = subject.united(bounds);
        else if (moving.contains(layer.object.value("parent").toInteger(-1))) moving.insert(layer.id);
        else if (!ancestors.contains(layer.id) && layer.visible && layer.opacity > 0 && !bounds.isEmpty() &&
                 bounds.intersects(QRectF(QPointF(),scene))) peers.append(bounds);
    }
}

double Guides::pitch(double scale) const
{
    double interval = options.spacing;
    while (interval * scale < 16) interval *= 2;
    return interval;
}

GuideMove Guides::move(QPointF raw, double scale) const
{
    GuideMove result{raw,{},{}};
    if ((!options.smart && !options.snap) || subject.isEmpty() || raw.isNull() ||
        scale <= 0 || !std::isfinite(scale)) return result;
    const auto moved = subject.translated(raw);
    auto axis = [&](bool vertical, std::optional<double> &line) {
        const double extent = vertical ? scene.width() : scene.height();
        const double step = pitch(scale);
        auto anchors = [vertical](QRectF box) -> std::array<double,3> {
            if (vertical) return {box.center().x(),box.left(),box.right()};
            return {box.center().y(),box.top(),box.bottom()};
        };
        double best = 5. / scale, correction = 0;
        for (double source : anchors(moved)) {
            auto consider = [&](double target) {
                const auto difference = target-source;
                if (target<0 || target>extent || std::abs(difference)>=best) return;
                best = std::abs(difference);
                correction = difference;
                line = target;
            };
            for (const auto &box : peers)
                for (double point : anchors(box)) consider(point);
            consider(extent/2);
            consider(0);
            consider(extent);
            if (options.thirds) { consider(extent/3); consider(2*extent/3); }
            if (options.grid) consider(std::round(source/step)*step);
        }
        return correction;
    };
    const QPointF correction(axis(true,result.x),axis(false,result.y));
    if (options.snap) result.delta += correction;
    return result;
}

void Guides::paint(QPainter &p, QRectF area, double unit, const GuideMove *drag) const
{
    if (scene.isEmpty() || area.isEmpty() || (!options.grid && !options.thirds && !drag)) return;
    p.save();
    p.setClipRect(area,Qt::IntersectClip);
    const auto sx = area.width()/scene.width(), sy = area.height()/scene.height();
    auto vertical = [&](double x) { p.drawLine(QLineF(x,area.top(),x,area.bottom())); };
    auto horizontal = [&](double y) { p.drawLine(QLineF(area.left(),y,area.right(),y)); };
    if (options.grid) {
        const double step = pitch(sx/unit);
        const auto clip = p.clipBoundingRect().intersected(area);
        for (auto color : {QColor(0,12,24,65),QColor(220,242,255,98)}) {
            p.setPen(QPen(color,unit));
            const double offset = color.red() ? 0 : unit;
            for (double x=area.left()+std::ceil((clip.left()-area.left())/(step*sx))*step*sx;
                 x<clip.right();x+=step*sx) vertical(x+offset);
            for (double y=area.top()+std::ceil((clip.top()-area.top())/(step*sy))*step*sy;
                 y<clip.bottom();y+=step*sy) horizontal(y+offset);
        }
    }
    if (options.thirds) {
        for (auto pen : {QPen(QColor(20,35,48,160),unit*2),QPen(QColor(241,249,255,220),unit)}) {
            p.setPen(pen);
            for (int i=1;i<=2;++i) {
                vertical(area.left()+i*area.width()/3);
                horizontal(area.top()+i*area.height()/3);
            }
        }
    }
    if (drag && (options.smart || options.snap)) {
        const auto x = area.left()+sx*drag->x.value_or(0);
        const auto y = area.top()+sy*drag->y.value_or(0);
        for (auto pen : {QPen(QColor(40,10,32,145),unit*2.5),QPen(QColor("#ff71b8"),unit*1.25)}) {
            p.setPen(pen);
            if (drag->x) vertical(x);
            if (drag->y) horizontal(y);
            if (drag->x && drag->y) {
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(QPointF(x,y),unit*4,unit*4);
            }
        }
    }
    p.restore();
}
} // namespace wpe
