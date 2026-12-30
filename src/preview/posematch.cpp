// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "posematch.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace wpe {
namespace {
// Select compact, spatially distinctive colours on both surfaces. Discard
// broad washes and repeated colours rather than guessing which copy to use.
struct Region {
    double x=0,y=0,squares=0;
    int n=0;
    void add(double a,double b)
    {
        x+=a; y+=b; squares+=a*a+b*b;
        ++n;
    }
    QPointF center() const {return {x/n,y/n};}
    bool compact(double radius) const
    {
        return n>=3 && squares*n-x*x-y*y<=double(n)*n*radius*radius;
    }
};

constexpr int Bins=4096;
QList<Region> regions(const QImage &surface,QRect area,int stride)
{
    QList<Region> bins(Bins);
    for (int y=area.top();y<=area.bottom();y+=stride)
        for (int x=area.left();x<=area.right();x+=stride) {
            const auto c=surface.pixel(x,y);
            if (qAlpha(c)<245) continue;
            const int index=((qRed(c)>>4)<<8) | ((qGreen(c)>>4)<<4) | (qBlue(c)>>4);
            bins[index].add(x+.5,y+.5);
        }
    return bins;
}

struct Pair {QPointF uv,point;};
double squared(QPointF point) {return QPointF::dotProduct(point,point);}

// Fit a 2x3 affine matrix to centered coordinates. The source uses the unit
// image square and destinations are physical pixels of the captured frame.
std::optional<QTransform> fit(const QList<Pair> &points)
{
    QPointF a,b;
    for (const auto &pair : points) {a+=pair.uv; b+=pair.point;}
    a/=points.size();
    b/=points.size();
    double xx=0,xy=0,yy=0;
    QPointF x,y;
    for (const auto &pair : points) {
        const auto p=pair.uv-a;
        xx+=p.x()*p.x(); xy+=p.x()*p.y(); yy+=p.y()*p.y();
        x+=(pair.point-b)*p.x();
        y+=(pair.point-b)*p.y();
    }
    const double det=xx*yy-xy*xy;
    if (det<.0006) return {};
    const auto u=(x*yy-y*xy)/det,v=(y*xx-x*xy)/det;
    const auto origin=b-u*a.x()-v*a.y();
    QTransform m(u.x(),u.y(),v.x(),v.y(),origin.x(),origin.y());
    if (std::abs(m.determinant())<90) return {};
    return m;
}

std::optional<QTransform> estimate(const QList<Pair> &pairs,double tolerance)
{
    const int count=int(pairs.size());
    if (count<10) return {};
    // Bounded deterministic samples keep CLI, MCP and the editor repeatable.
    // A non-collinear triple supplies a hypothesis. Refit using its consensus.
    quint32 seed=0x4279a37u;
    auto index=[&]{
        seed=1664525u*seed+1013904223u;
        return int((quint64(seed)*count)>>32);
    };
    QList<Pair> best,inside;
    const double limit=tolerance*tolerance;
    double error=0;
    for (int t=0;t<160;++t) {
        const auto model=fit({pairs.at(index()),pairs.at(index()),pairs.at(index())});
        if (!model) continue;
        inside.clear();
        double sum=0;
        for (const auto &pair : pairs) {
            const auto loss=squared(model->map(pair.uv)-pair.point);
            if (loss>limit) continue;
            sum+=loss;
            inside.append(pair);
        }
        if (inside.size()<best.size() || (inside.size()==best.size() && sum>=error)) continue;
        error=sum;
        best.swap(inside);
        if (best.size()==count && error/count<.25) break;
    }
    if (best.size()<9 || best.size()*5<count) return {};
    // Local colour clusters do not justify extrapolation to distant corners.
    double x0=1,x1=0,y0=1,y1=0;
    for (const auto &pair : std::as_const(best)) {
        x0=qMin(x0,pair.uv.x()); x1=qMax(x1,pair.uv.x());
        y0=qMin(y0,pair.uv.y()); y1=qMax(y1,pair.uv.y());
    }
    if (x1-x0<.32 || y1-y0<.32) return {};
    return fit(best);
}

double span(const QTransform &m,bool x)
{
    return x ? std::hypot(m.m11(),m.m12()) : std::hypot(m.m21(),m.m22());
}
} // namespace

std::optional<LivePick> matchPose(const Layer &layer,QPointF click,const QImage &frame,
                                  const QTransform &toFrame,int &budget)
{
    if (layer.proxy.isNull() || layer.rect.isEmpty() || !layer.world.isInvertible() ||
        layer.opacity<.85 || !layer.visible || frame.isNull() || layer.blendMode()!=0) return {};
    const auto &r=layer.rect;
    const auto unit=QTransform(r.width(),0,0,r.height(),r.x(),r.y())*layer.imageMatrix();
    const auto native=unit*toFrame;
    const double width=span(native,true),height=span(native,false);
    const double longest=qMax(width,height);
    if (qMin(width,height)<14 || longest>qMax(frame.width(),frame.height())*.9) return {};
    const auto at=toFrame.map(click);
    const int radius=int(std::ceil(longest*2));
    const auto area=frame.rect().intersected(QRect(int(at.x())-radius,int(at.y())-radius,2*radius+1,2*radius+1));
    if (area.isEmpty()) return {};
    constexpr int cost=3200;
    if (budget<cost) {budget=0;return {};}
    budget-=cost;
    const int step=1+qMax(area.width(),area.height())/321;
    const double edge=qMax(layer.proxy.width(),layer.proxy.height());
    auto src=regions(layer.proxy,layer.proxy.rect(),1+int(edge)/181);
    int compact=0;
    for (const auto &bin : std::as_const(src)) if (bin.compact(.07*edge)) ++compact;
    if (compact<10) return {};
    const auto dst=regions(frame,area,step);
    QList<Pair> pairs;
    for (int i=0;i<Bins;++i) {
        if (!src.at(i).compact(.07*edge) || !dst.at(i).compact(.12*longest)) continue;
        const auto p=src.at(i).center();
        pairs.append({{p.x()/layer.proxy.width(),p.y()/layer.proxy.height()},dst.at(i).center()});
        if (pairs.size()==256) break;
    }
    const auto model=estimate(pairs,std::max({2.,step*1.25,longest*.018}));
    if (!model) return {};
    for (const auto horizontal : {true,false}) {
        const double factor=span(*model,horizontal)/span(native,horizontal);
        if (factor<.25 || factor>4.) return {};
    }
    const auto correction=unit.inverted()*(*model)*toFrame.inverted();
    if (!correction.isInvertible() || !layer.hit(correction.inverted().map(click))) return {};

    // Validate against another grid of opaque source pixels. Never select on
    // the strength of a bounding box or the colour centroids alone.
    int valid=0,seen=0,spread=0;
    QRgb first=0;
    for (int j=0;j<17;++j) for (int i=0;i<17;++i) {
        const double u=(i+.5)/17,v=(j+.5)/17;
        const auto color=layer.proxy.pixel(int(u*layer.proxy.width()),int(v*layer.proxy.height()));
        const auto p=model->map(QPointF(u,v));
        if (qAlpha(color)<245 || p.x()<0 || p.x()>=frame.width() || p.y()<0 || p.y()>=frame.height()) continue;
        ++seen;
        auto difference=[color](QRgb b){
            return std::abs(qRed(color)-qRed(b))+std::abs(qGreen(color)-qGreen(b))+std::abs(qBlue(color)-qBlue(b));
        };
        if (difference(frame.pixel(int(p.x()),int(p.y())))>=50) continue;
        if (!valid++) first=color;
        spread=qMax(spread,difference(first));
    }
    if (seen<40 || valid<32 || valid*100<seen*64 || spread<100) return {};
    LivePick result{layer.id,correction.map(layer.anchor())-layer.anchor(),true};
    result.correction=correction;
    result.agreement=double(valid)/seen;
    return result;
}
} // namespace wpe
