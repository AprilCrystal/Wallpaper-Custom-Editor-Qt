// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "layout.h"
#include <cmath>

namespace wpe {
QJsonObject LivePick::json() const
{
    QJsonObject value{{"source",matched ? "frame" : id ? "document" : "none"},
                      {"dx",offset.x()},{"dy",offset.y()}};
    if (id) value.insert("id",*id);
    return value;
}

namespace {
struct Probe { QPointF rel; QRgb color; };
int distance(QRgb a,QRgb b)
{
    return std::abs(qRed(a)-qRed(b))+std::abs(qGreen(a)-qGreen(b))+std::abs(qBlue(a)-qBlue(b));
}

// Search translations that could put an opaque part of this layer under the
// click. Use the very frame being displayed, without running any scene code.
std::optional<QPointF> match(const Layer &layer,QPointF click,const QImage &frame,
                             const QTransform &toFrame,int &budget)
{
    if (layer.proxy.isNull() || layer.rect.isEmpty() || !layer.world.isInvertible() ||
        layer.opacity<.85 || !layer.visible) return {};
    const auto image=layer.imageMatrix()*toFrame;
    const auto box=image.mapRect(layer.rect);
    if (box.width()<8 || box.height()<8 || box.width()>frame.width()*.85 || box.height()>frame.height()*.85)
        return {};
    QList<Probe> probes;
    int spread=0;
    for (int j=0;j<13;++j) for (int i=0;i<13;++i) {
        const double u=(i+.5)/13, v=(j+.5)/13;
        auto color=layer.proxy.pixel(int(u*layer.proxy.width()),int(v*layer.proxy.height()));
        if (qAlpha(color)<245) continue;
        if (!probes.isEmpty()) spread=qMax(spread,distance(probes.first().color,color));
        probes.append({image.map(layer.rect.topLeft()+QPointF(u*layer.rect.width(),v*layer.rect.height()))-box.center(),color});
    }
    if (probes.size()<12 || spread<100) return {};
    const auto at=toFrame.map(click);
    const auto inv=toFrame.inverted();
    const auto step=qMax(1,int(std::ceil(qMax(box.width(),box.height())/64)));
    double best=40;
    QPointF center;
    auto test=[&](QPointF candidate) {
        if (--budget<0) return;
        if (!layer.hit(click-inv.map(candidate-box.center()))) return;
        int error=0, valid=0;
        for (auto &sample : std::as_const(probes)) {
            const auto point=candidate+sample.rel;
            if (point.x()<0 || point.y()<0 || point.x()>=frame.width() || point.y()>=frame.height()) return;
            int diff=distance(sample.color,frame.pixel(int(point.x()),int(point.y())));
            error+=qMin(200,diff);
            valid+=diff<50;
            if (error>=best*probes.size()) return;
        }
        if (valid*5<probes.size()*4) return;
        best=double(error)/probes.size();
        center=candidate;
    };
    for (int y=0;y<=box.height() && budget>0;y+=step)
        for (int x=0;x<=box.width() && budget>0;x+=step)
            test(at+QPointF(x-box.width()/2,y-box.height()/2));
    if (best>=40) return {};
    auto coarse=center;
    for (int y=-step;y<=step && budget>0;++y)
        for (int x=-step;x<=step && budget>0;++x) test(coarse+QPointF(x,y));
    return inv.map(center-box.center());
}
}

LivePick Layout::pickLive(QPointF point,const QImage &frame) const
{
    LivePick fallback{pick(point),{},false};
    if (size.isEmpty() || frame.isNull() || !QRectF(QPointF(),size).contains(point)) return fallback;
    const auto toFrame=QTransform::fromScale(double(frame.width())/size.width(),double(frame.height())/size.height());
    int budget=70000;
    for (auto it=layers.crbegin();it!=layers.crend() && budget>0;++it) {
        if (it->locked || !it->object.value("origin").toObject().value("script").isString()) continue;
        if (auto shift=match(*it,point,frame,toFrame,budget)) return {it->id,*shift,true};
    }
    return fallback;
}
} // namespace wpe
