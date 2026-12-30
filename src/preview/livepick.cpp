// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "layout.h"
#include <cmath>

namespace wpe {
QJsonObject LivePick::json() const
{
    QJsonObject value{{"source",matched ? "frame" : projected ? "project-defaults" : id ? "document" : "none"},
                      {"dx",offset.x()},{"dy",offset.y()}};
    if (id) {
        value.insert("id",*id);
        value.insert("boundsOnly",boundsOnly);
        if (matched) value.insert("agreement",agreement);
    }
    return value;
}

QJsonObject HitList::json(const Layout &layout) const
{
    auto value=primary.json();
    QJsonArray rows;
    for (const auto &hit : candidates) {
        auto row=hit.json();
        const auto &layer=layout.at(*hit.id);
        row.insert("name",layer.object.value("name").toString());
        row.insert("moving",layer.moving);
        rows.append(row);
    }
    value.insert("candidates",rows);
    value.insert("limited",limited);
    return value;
}

LivePick HitList::choose(qint64 id) const
{
    for (const auto &hit : candidates) if (hit.id==id) return hit;
    throw pkg::Error("The requested layer is not a candidate at this point");
}

namespace {
struct Probe { QPointF rel; QRgb color; };
int distance(QRgb a,QRgb b)
{
    return std::abs(qRed(a)-qRed(b))+std::abs(qGreen(a)-qGreen(b))+std::abs(qBlue(a)-qBlue(b));
}

// Search translations of the existing affine transform in the displayed frame.
// A partly covered or clipped layer must still agree at many distinct, opaque
// positions. The agreement fraction is a measurement, not an ID or probability.
std::optional<LivePick> match(const Layer &layer,QPointF click,const QImage &frame,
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
    const int step=qMax(1,int(std::ceil(qMax(box.width(),box.height())/64)));
    const int minimum=qMax(12,int(probes.size()*0.45));
    double best=1e9, agreement=0;
    bool refining=false;
    QPointF center;
    auto test=[&](QPointF candidate) {
        --budget;
        if (!layer.hit(click-inv.map(candidate-box.center()))) return;
        int error=0, valid=0, seen=0, variety=0;
        QRgb first=0;
        for (const auto &sample : std::as_const(probes)) {
            const auto point=candidate+sample.rel;
            if (point.x()<0 || point.y()<0 || point.x()>=frame.width() || point.y()>=frame.height()) continue;
            const int diff=distance(sample.color,frame.pixel(int(point.x()),int(point.y())));
            ++seen;
            error+=qMin(80,diff);
            if (diff<50) {
                if (!valid++) first=sample.color;
                variety=qMax(variety,distance(first,sample.color));
            }
            if ((seen-valid)*100>probes.size()*(refining ? 38 : 57) || error>=best*probes.size()) return;
        }
        if (seen<minimum || valid<12 || valid*100<seen*(refining ? 62 : 43) || variety<85) return;
        const double score=double(error)/seen + 5.*(probes.size()-seen)/probes.size();
        if (score>=best || score>=(refining ? 44 : 58)) return;
        best=score;
        center=candidate;
        agreement=double(valid)/seen;
    };
    for (int y=0;y<=box.height() && budget>0;y+=step)
        for (int x=0;x<=box.width() && budget>0;x+=step)
            test(at+QPointF(x-box.width()/2,y-box.height()/2));
    if (!agreement) return {};
    const auto coarse=center;
    // Coarse positions can be several pixels away from a high-frequency
    // texture. Only a refined, independently accepted position may win.
    if (agreement<.62 || best>=44) { best=1e9; agreement=0; }
    refining=true;
    for (int y=-step;y<=step && budget>0;++y)
        for (int x=-step;x<=step && budget>0;++x) test(coarse+QPointF(x,y));
    const auto fine=center;
    for (int y=-1;y<=1 && budget>0;++y)
        for (int x=-1;x<=1 && budget>0;++x) test(fine+QPointF(x*.5,y*.5));
    if (!agreement) return {};
    LivePick result{layer.id,inv.map(center-box.center()),true};
    result.agreement=agreement;
    return result;
}

bool foreground(const Layer &layer,QPointF local,QRgb pixel)
{
    if (layer.proxy.isNull() || layer.opacity<.98 || layer.composition()!=QPainter::CompositionMode_SourceOver)
        return false;
    const auto p=layer.imageMatrix().inverted().map(local)-layer.rect.topLeft();
    const int x=qBound(0,int(p.x()/layer.rect.width()*layer.proxy.width()),layer.proxy.width()-1);
    const int y=qBound(0,int(p.y()/layer.rect.height()*layer.proxy.height()),layer.proxy.height()-1);
    const auto color=layer.proxy.pixel(x,y);
    return qAlpha(color)>=250 && distance(color,pixel)<45;
}

bool translated(const QTransform &a,const QTransform &b)
{
    return a.m11()==b.m11() && a.m12()==b.m12() && a.m21()==b.m21() && a.m22()==b.m22();
}
} // namespace

HitList Layout::hits(QPointF point,const QImage &frame,const Layout *defaults) const
{
    HitList result;
    if (size.isEmpty() || !(point.x()>=0 && point.y()>=0 && point.x()<size.width() && point.y()<size.height()))
        return result;
    const auto toFrame=QTransform::fromScale(double(frame.width())/size.width(),double(frame.height())/size.height());
    int budget=70000;
    LivePick fallback;
    const auto at=toFrame.map(point);
    const QRgb pixel=frame.isNull() ? 0 : frame.pixel(qMin(frame.width()-1,int(at.x())),qMin(frame.height()-1,int(at.y())));
    for (auto it=layers.crbegin();it!=layers.crend();++it) {
        if (it->locked || it->rect.isEmpty() || !it->world.isInvertible()) continue;
        const auto &pose=defaults && defaults->index.contains(it->id) ? defaults->at(it->id) : *it;
        if (!pose.visible || pose.opacity<=0) continue;
        LivePick hit{it->id,{}};
        if (it->moving && !frame.isNull()) {
            if (budget<=0) result.limited=true;
            else if (auto found=match(*it,point,frame,toFrame,budget)) hit=*found;
            if (budget<=0) result.limited=true;
        }
        if (!hit.matched && defaults && translated(it->world,pose.world)) {
            hit.offset=pose.anchor()-it->anchor();
            hit.projected=!hit.offset.isNull();
        }
        const auto local=point-hit.offset;
        if (!hit.matched && !it->hit(local)) {
            // Include text whitespace, carriers, transparent holes and group bounds
            // only as explicit alternatives. An ordinary click passes through.
            if (!it->rect.contains(it->imageMatrix().inverted().map(local))) continue;
            hit.boundsOnly=true;
        }
        result.candidates.append(hit);
        if (hit.boundsOnly) continue;
        if (!fallback.id) fallback=hit;
        if (!result.primary.id && (frame.isNull() || hit.matched || foreground(*it,local,pixel)))
            result.primary=hit;
    }
    if (!result.primary.id) result.primary=fallback;
    return result;
}
} // namespace wpe
