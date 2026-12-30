// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "mask.h"
#include "scene/components.h"
#include <QPainter>
#include <QtMath>
#include <cmath>
#include <cstring>

namespace wpe {
using pkg::Error;
namespace {
void checkSize(QSize size)
{
    if (size.isEmpty() || size.width()>8192 || size.height()>8192 ||
        qint64(size.width())*size.height()>32*1024*1024) throw Error("Unsupported mask dimensions");
}

void checkPoint(QPointF p, QSize size)
{
    if (!qIsFinite(p.x()) || !qIsFinite(p.y()) || p.x()<0 || p.y()<0 ||
        p.x()>=size.width() || p.y()>=size.height()) throw Error("Point outside mask");
}
}

MaskDraft::MaskDraft(scene::Document &doc,Renderer &renderer,const QJsonObject &args)
    : id(args.value("id").toInteger()), assetVersion(doc.assetVersion()), layer(doc.get(id,"").toObject())
{
    if (doc.locked(id)) throw Error("Layer is locked");
    const int index=args.value("index").toInt(-1), pass=args.value("pass").toInt(), slot=args.value("slot").toInt(-1);
    target={{"index",index},{"pass",pass},{"slot",slot}};
    const auto stack=scene::effectStack(doc,id);
    const auto effect=stack.value("effects").toArray().at(index).toObject();
    const auto channel=effect.value("passes").toArray().at(pass).toObject();
    QJsonObject mask;
    for (const auto &v : channel.value("masks").toArray())
        if (v.toObject().value("slot").toInt()==slot) mask=v.toObject();
    direction=mask.value("mode")=="flowmask";
    if (!direction && mask.value("mode")!="opacitymask") throw Error("Choose a declared opacity or flow mask");
    const auto source=layer.value("effects").toArray().at(index).toObject().value("passes").toArray().at(pass).toObject();
    const auto textures=source.value("textures");
    const auto old=textures.toArray().at(slot);
    if ((!textures.isUndefined() && !textures.isNull() && !textures.isArray()) ||
        (!old.isUndefined() && !old.isNull() && !old.isString()))
        throw Error("Cannot paint over a bound texture");
    if (mask.value("active").toBool()) {
        texture=mask.value("texture").toString();
        const auto entry="materials/"+texture+".tex";
        const auto info=renderer.textures.info(entry);
        if (!info.frames.isEmpty() || info.pages.size()!=1 || info.codec=="MP4")
            throw Error("Painting requires a static mask");
        checkSize(info.size());
        pixels=renderer.textures.image(entry).convertToFormat(QImage::Format_RGBA8888);
        if (pixels.isNull()) throw Error("Cannot decode mask");
    }
    // The layer is a drawing reference only. An engine-only carrier can still
    // have a perfectly usable mask even though it has no local base image.
    try { base=renderer.layer(id,2048).pixels; } catch (const Error &) {}
    if (pixels.isNull()) {
        auto size=layerBounds(layer,base.size()).size().toSize();
        if (size.isEmpty()) size=base.size();
        checkSize(size);
        pixels=QImage(size,QImage::Format_RGBA8888);
        if (pixels.isNull()) throw Error("Cannot allocate mask");
        pixels.fill(direction ? QColor(127,127,0) : QColor(0,0,0));
    }
    initial=pixels;
}

QJsonObject MaskDraft::status() const
{
    auto state=target;
    state.insert("id",id);
    state.insert("mode",direction ? "flowmask":"opacitymask");
    state.insert("texture",texture);
    state.insert("width",pixels.width());
    state.insert("height",pixels.height());
    state.insert("hasBackground",!base.isNull());
    state.insert("dirty",dirty());
    state.insert("undoCount",position);
    state.insert("redoCount",history.size()-position);
    return state;
}

void MaskDraft::begin(MaskBrush brush)
{
    if (!before.isNull()) throw Error("A stroke is already in progress");
    if (!(brush.radius>=.5 && brush.radius<=1024 && brush.strength>=0 && brush.strength<=1 &&
          brush.feather>=0 && brush.feather<=1 && brush.angle>=-360 && brush.angle<=360))
        throw Error("Brush settings out of range");
    pen=brush;
    coverage=QImage(size(),QImage::Format_Grayscale8);
    if (coverage.isNull()) throw Error("Cannot allocate brush coverage");
    coverage.fill(0);
    before=pixels;
    bounds={};
}

QRect MaskDraft::segment(QPointF a,QPointF b)
{
    if (before.isNull()) throw Error("No active stroke");
    checkPoint(a,size());
    checkPoint(b,size());
    const QPointF delta=b-a;
    const double length2=QPointF::dotProduct(delta,delta);
    const auto r=pen.radius;
    const QRect area=QRectF(a,b).normalized().adjusted(-r,-r,r,r).toAlignedRect()
                         .adjusted(0,0,1,1).intersected(pixels.rect());
    const auto angle=qDegreesToRadians(pen.angle);
    const int red=direction ? 127+(pen.erase?0:qRound(127*std::cos(angle))) : (pen.erase?0:255);
    const int green=127+(pen.erase?0:qRound(127*std::sin(angle)));
    // A single stroke is the union of round-ended segments. Using maximum
    // coverage prevents dense mouse events from darkening the same pixel twice.
    for (int y=area.top();y<=area.bottom();++y) {
        auto *out=pixels.scanLine(y);
        const auto *in=before.constScanLine(y);
        auto *covered=coverage.scanLine(y);
        for (int x=area.left();x<=area.right();++x) {
            const QPointF v=QPointF(x,y)-a;
            const double t=length2 ? qBound(0.,QPointF::dotProduct(v,delta)/length2,1.) : 0;
            const auto d=v-delta*t;
            const double dist2=QPointF::dotProduct(d,d);
            if (dist2>r*r) continue;
            double fade=1;
            if (pen.feather>0) {
                fade=qBound(0.,(r-std::sqrt(dist2))/(pen.feather*r),1.);
                fade=fade*fade*(3-2*fade);
            }
            const int alpha=qRound(255*fade*pen.strength);
            if (alpha<=covered[x]) continue;
            covered[x]=uchar(alpha);
            auto mix=[&](int c,int goal){return uchar(((255-alpha)*in[4*x+c]+alpha*goal+127)/255);};
            out[4*x]=mix(0,red);
            if (direction) out[4*x+1]=mix(1,green);
        }
    }
    bounds|=area;
    return area;
}

void MaskDraft::finish()
{
    if (before.isNull()) return;
    if (bounds.isEmpty()) { cancel();return; }
    Change c{bounds,before.copy(bounds),pixels.copy(bounds)};
    if (c.before.isNull() || c.after.isNull()) {cancel();throw Error("Cannot save stroke history");}
    if (c.before==c.after) {cancel();return;}
    before={};
    coverage={};
    while (canRedo()) bytes-=2*history.takeLast().before.sizeInBytes();
    bytes+=2*c.before.sizeInBytes();
    history.append(std::move(c));
    while (history.size()>1 && (bytes>128*1024*1024 || history.size()>128))
        bytes-=2*history.takeFirst().before.sizeInBytes();
    position=history.size();
}

void MaskDraft::cancel()
{
    if (!before.isNull()) pixels=before;
    before={};
    coverage={};
}

void MaskDraft::stroke(const MaskBrush &brush,const QList<QPointF> &points)
{
    if (points.isEmpty() || points.size()>4096) throw Error("Expected 1 to 4096 points");
    qint64 work=0;
    QPointF last=points.first();
    for (const auto &point:points) {
        checkPoint(point,size());
        const auto d=point-last;
        const auto pad=2*qCeil(qBound(.5,brush.radius,1024.))+3;
        work+=qint64(qCeil(qAbs(d.x()))+pad)*(qCeil(qAbs(d.y()))+pad);
        if (work>256*1024*1024) throw Error("Stroke too large, split it into shorter segments");
        last=point;
    }
    begin(brush);
    last=points.first();
    for (const auto &point:points) {segment(last,point); last=point;}
    finish();
}

void MaskDraft::step(bool redo)
{
    if (!before.isNull() || !(redo?canRedo():canUndo())) throw Error("No mask history in this direction");
    const auto &change=history.at(redo ? position++ : --position);
    const auto &part=redo ? change.after : change.before;
    for (int y=0;y<part.height();++y)
        std::memcpy(pixels.scanLine(y+change.area.y())+4*change.area.x(),part.constScanLine(y),part.width()*4);
}

QImage MaskDraft::overlay(QRect area) const
{
    area=area.intersected(pixels.rect());
    QImage result(area.size(),QImage::Format_RGBA8888);
    if (result.isNull()) return {};
    for (int y=0;y<area.height();++y) {
        auto *dst=result.scanLine(y);
        const auto *src=pixels.constScanLine(y+area.y())+4*area.x();
        for (int x=0;x<area.width();++x,src+=4,dst+=4) {
            dst[0]=direction ? src[0] : 255;
            dst[1]=direction ? src[1] : 65;
            dst[2]=direction ? 210 : 55;
            dst[3]=direction ? qMin(210,qRound(1.65*std::hypot(src[0]-127,src[1]-127))) : src[0]*3/4;
        }
    }
    return result;
}

bool MaskDraft::apply(scene::Document &doc) const
{
    if (!before.isNull()) throw Error("Finish the current stroke");
    if (!dirty()) return false;
    if (doc.assetVersion()!=assetVersion || doc.get(id,"").toObject()!=layer)
        throw Error("Layer or assets changed while painting. Reopen the mask");
    scene::editEffect(doc,id,"effect_mask",target,pixels);
    return true;
}
} // namespace wpe
