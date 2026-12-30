// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "blend.h"
#include "scene/blend.h"
#include <algorithm>
#include <cmath>

namespace wpe::composite {
namespace {
bool textPass(const Layer &layer)
{
    const int mode=layer.blendMode();
    return mode!=0 && mode!=31 && scene::blend::supported(mode) && layer.isText();
}

bool custom(const Layer &layer)
{
    if (textPass(layer)) return true;
    const int mode=layer.blendMode();
    // The Qt raster operations cover the common separable cases. A few
    // similarly named operations have different endpoints or opacity order.
    switch (mode) {
    case 0: case 1: case 2: case 6: case 7: case 11: case 13: case 18: case 19: return false;
    default: return scene::blend::supported(mode);
    }
}

double burn(double base,double source)
{
    return source<=0 ? 0 : std::max(0.,1.-(1.-base)/source);
}

double dodge(double base,double source)
{
    return source>=1 ? 1 : std::min(1.,base/(1.-source));
}

// Channel calculations use straight components. Do not clamp all the results
// here. For example, 9 saturates before interpolating while 31 saturates after.
double component(int mode,double b,double s,double peak)
{
    switch (mode) {
    case 1: return std::min(b,s);
    case 2: return b*s;
    case 3: return burn(b,s);
    case 4: case 20: return std::max(0.,b+s-1);
    case 5: return std::min(b,s);
    case 6: return std::max(b,s);
    case 7: return b+s-b*s;
    case 8: return dodge(b,s);
    case 9: return std::min(1.,b+s);
    case 10: return std::max(b,s);
    case 11: return b<.5 ? 2*b*s : 1-2*(1-b)*(1-s);
    case 12: return b+(2*s-1)*(s<.5 ? b*(1-b) : std::sqrt(b)-b);
    case 13: return s<.5 ? 2*b*s : 1-2*(1-b)*(1-s);
    case 14: return s<.5 ? burn(b,2*s) : dodge(b,2*s-1);
    case 15: return std::max(0.,b+2*s-1);
    case 16: return s<.5 ? std::min(b,2*s) : std::max(b,2*s-1);
    case 17: return component(14,b,s,peak)>=.5 ? 1 : 0;
    case 18: return std::abs(b-s);
    case 19: return b+s-2*b*s;
    case 21: return dodge(b*b,s);
    case 22: return dodge(s*s,b);
    case 23: return 1-std::abs(b-s);
    case 24: return (b+s)*.5;
    case 25: return 1-std::abs(1-b-s);
    case 30: return peak*s;
    case 31: return b+s;
    case 32: return b*(1+s);
    default: return s;
    }
}

QRgb hsl(int mode,QRgb b,QRgb s)
{
    const auto first=QColor::fromRgb(b).toHsl();
    const auto second=QColor::fromRgb(s).toHsl();
    const auto hue=(mode==26 || mode==28) ? second.hslHueF() : first.hslHueF();
    const auto sat=(mode==27 || mode==28) ? second.hslSaturationF() : first.hslSaturationF();
    return QColor::fromHslF(std::max(0.f,hue),sat,mode==29 ? second.lightnessF() : first.lightnessF()).rgb();
}

QRgb mixPixel(QRgb prior,QRgb input,int mode,double opacity,bool text)
{
    if (qAlpha(input)==0) return prior;
    const auto raw=input;
    const auto coverage=opacity*qAlpha(input)/255.;
    const auto oldAlpha=qAlpha(prior)/255.;
    const auto base=qUnpremultiply(prior);
    // Isolated native glyph tests show a precomposited color before the
    // blend pass. Min/max ignore that pass's weight, not the glyph coverage.
    // With no backplate keep normal source-over on the uncovered part.
    double a=coverage;
    if (text && oldAlpha>0) {
        const auto pre=[&](int b,int s){return qRound(b+(s-b)*coverage);};
        input=qRgb(pre(qRed(base),qRed(input)),pre(qGreen(base),qGreen(input)),pre(qBlue(base),qBlue(input)));
        a=scene::blend::ignoresOpacity(mode) ? 1. : coverage*coverage;
    }
    const int alpha=qRound(255*(coverage+oldAlpha*(1.-coverage)));
    const auto peak=mode==30 ? std::max({qRed(base),qGreen(base),qBlue(base)})/255. : 0.;
    const bool hueFamily=mode>=26 && mode<=29;
    const auto color=hueFamily ? hsl(mode,base,input) : 0;
    auto channel=[&](int old,int b,int s,int h,int straight) {
        const auto blend=hueFamily ? double(h) : component(mode,b/255.,s/255.,peak)*255.;
        // Keep premultiplied storage, and uncovered source color where
        // the backplate is transparent. Never emit RGB above alpha.
        return qBound(0,qRound(old+a*(oldAlpha*blend-old)+coverage*(1.-oldAlpha)*straight),alpha);
    };
    return qRgba(channel(qRed(prior),qRed(base),qRed(input),qRed(color),qRed(raw)),
                 channel(qGreen(prior),qGreen(base),qGreen(input),qGreen(color),qGreen(raw)),
                 channel(qBlue(prior),qBlue(base),qBlue(input),qBlue(color),qBlue(raw)),alpha);
}
} // namespace


bool draw(QImage &target,const Layer &layer,const QTransform &view,const QRectF &rect,const QImage &source)
{
    if (target.format()!=QImage::Format_ARGB32_Premultiplied || source.isNull()) return false;
    if (!layer.drawn() || rect.isEmpty()) return true;
    const auto matrix=layer.imageMatrix()*view;
    const int mode=layer.blendMode();
    if (!custom(layer)) {
        QPainter painter(&target);
        if (!painter.isActive()) return false;
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setWorldTransform(matrix);
        painter.setCompositionMode(layer.composition());
        painter.setOpacity(layer.opacity);
        painter.drawImage(rect,source);
        return true;
    }

    const auto bounds=matrix.mapRect(rect);
    const auto area=bounds.intersected(QRectF(target.rect())).toAlignedRect().intersected(target.rect());
    if (area.isEmpty() || !matrix.isInvertible()) return true;
    const bool text=textPass(layer);
    const bool ignore=layer.ignoresOpacity();
    const auto opacity=ignore ? 1. : layer.opacity;
    // Integer placement can read the original straight RGB, including the
    // color of fully transparent texels in min/max modes.
    if (matrix.type()<=QTransform::TxTranslate && bounds.size()==source.size() &&
        area.width()<=source.width() && area.height()<=source.height() &&
        std::trunc(bounds.x())==bounds.x() && std::trunc(bounds.y())==bounds.y() &&
        bounds.toAlignedRect().size()==source.size() && source.format()==QImage::Format_RGBA8888) {
        const QPoint offset=area.topLeft()-bounds.topLeft().toPoint();
        for (int row=0;row<area.height();++row) {
            const auto *src=source.constScanLine(row+offset.y())+4*offset.x();
            auto *dst=reinterpret_cast<QRgb *>(target.scanLine(area.top()+row))+area.left();
            for (int x=0;x<area.width();++x,src+=4)
                dst[x]=mixPixel(dst[x],qRgba(src[0],src[1],src[2],ignore ? 255 : src[3]),mode,opacity,text);
        }
        return true;
    }

    // Let Qt rasterize only the transformed footprint into bounded strips.
    // Zero outside a rotated quad must stay transparent even for min/max.
    const auto pixels=ignore ? source.convertToFormat(QImage::Format_RGB32) : source;
    if (pixels.isNull()) return false;
    const int rows=qBound(1,1048576/area.width(),area.height());
    QImage strip(area.width(),rows,QImage::Format_ARGB32);
    if (strip.isNull()) return false;
    for (int top=area.top();top<=area.bottom();top+=rows) {
        const int count=qMin(rows,area.bottom()-top+1);
        strip.fill(0);
        {
            QPainter raster(&strip);
            if (!raster.isActive()) return false;
            raster.setRenderHint(QPainter::SmoothPixmapTransform);
            raster.setCompositionMode(QPainter::CompositionMode_Source);
            raster.setWorldTransform(matrix*QTransform::fromTranslate(-area.left(),-top));
            raster.drawImage(rect,pixels);
        }
        for (int row=0;row<count;++row) {
            const auto *src=reinterpret_cast<const QRgb *>(strip.constScanLine(row));
            auto *dst=reinterpret_cast<QRgb *>(target.scanLine(top+row))+area.left();
            for (int x=0;x<area.width();++x) dst[x]=mixPixel(dst[x],src[x],mode,opacity,text);
        }
    }
    return true;
}

bool drag(QPainter &painter,const Layout &layout,const QRectF &viewport)
{
    const auto view=painter.worldTransform();
    const QRectF frame(QPointF(),layout.size);
    const bool needsBacking=std::any_of(layout.layers.cbegin(),layout.layers.cend(),[](const Layer &l){
        return l.drawn() && !l.proxy.isNull() && custom(l);
    });
    if (!needsBacking) {
        painter.save();
        painter.setClipRect(frame,Qt::IntersectClip);
        painter.fillRect(frame,QColor::fromRgba(layout.background));
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        for (const auto &layer : layout.layers) {
            if (!layer.drawn() || layer.proxy.isNull()) continue;
            painter.setWorldTransform(layer.imageMatrix()*view);
            painter.setCompositionMode(layer.composition());
            painter.setOpacity(layer.opacity);
            painter.drawImage(layer.rect,layer.proxy);
        }
        painter.restore();
        return true;
    }

    const auto visible=view.mapRect(frame).intersected(viewport);
    if (visible.isEmpty()) return true;
    // Bound the backing surface even with a huge scene and high DPI zoom.
    const auto scale=qMin(painter.device()->devicePixelRatioF(),std::sqrt(16777216./(visible.width()*visible.height())));
    const auto w=qMax(1,qRound(visible.width()*scale)), h=qMax(1,qRound(visible.height()*scale));
    QImage backing(w,h,QImage::Format_ARGB32_Premultiplied);
    if (backing.isNull()) return false;
    backing.fill(layout.background);
    const auto transform=view*QTransform::fromTranslate(-visible.x(),-visible.y())
        *QTransform::fromScale(w/visible.width(),h/visible.height());
    for (const auto &layer : layout.layers)
        if (layer.drawn() && !layer.proxy.isNull() && !draw(backing,layer,transform,layer.rect,layer.proxy)) return false;
    painter.save();
    painter.resetTransform();
    painter.drawImage(visible,backing);
    painter.restore();
    return true;
}
} // namespace wpe::composite
