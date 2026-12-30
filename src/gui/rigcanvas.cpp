// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigcanvas.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>
#include <algorithm>

namespace wpe::gui {
namespace {
using namespace scene::rig;
using Obj=QJsonObject;
using Points=QList<QPointF>;

struct Sheet {
    int clip=-1,frame=0,vertex=-1,bone=-1;
    bool weights=false,wire=true,dots=false,joints=true;
};

QPointF xy(const QVector3D &p) { return {p.x(),p.y()}; }

QRectF bounds(const Model &m)
{
    auto low=xy(m.vertex(0).point), high=low;
    auto include=[&](const QPointF &p) {
        low.setX(qMin(low.x(),p.x()));
        low.setY(qMin(low.y(),p.y()));
        high.setX(qMax(high.x(),p.x()));
        high.setY(qMax(high.y(),p.y()));
    };
    for (int i=1;i<m.count;++i) include(xy(m.vertex(i).point));
    const auto rest=m.pose();
    for (const auto &t : rest.joints) include(xy(t.map(QVector3D())));
    return {low,high};
}

qreal unit(QSizeF window,const QRectF &area)
{
    return qMax(.000001,qMin((window.width()-52)/qMax(area.width(),1.),
                              (window.height()-52)/qMax(area.height(),1.)));
}

QTransform camera(QSizeF size,QPointF center,qreal mag,QPointF pan)
{
    return QTransform(mag,0,0,-mag,size.width()*.5+pan.x()-center.x()*mag,
                      size.height()*.5+pan.y()+center.y()*mag);
}

double weight(const Vertex &v,int b)
{
    double w=0;
    for (int k=0;k<4;++k) if (v.bones[k]==b) w+=v.weights[k];
    return qBound(0.,w,1.);
}

QColor heat(double value)
{
    // Five evenly spaced stops. The numeric values are also available in
    // the inspector, so the hue is not the only way to read an influence.
    static const QColor stops[]={{54,89,151},{54,155,181},{87,194,144},{237,194,82},{223,80,55}};
    const double f=qBound(0.,value,1.)*4;
    const int i=qMin(3,int(f));
    const auto channel=[&](int a,int b){return qRound(a+(f-i)*(b-a));};
    return QColor(channel(stops[i].red(),stops[i+1].red()),
                  channel(stops[i].green(),stops[i+1].green()),
                  channel(stops[i].blue(),stops[i+1].blue()));
}

double cross(QPointF a,QPointF b) { return a.x()*b.y()-a.y()*b.x(); }

// Interpolate the actual UVs inside each triangle. A fixed work limit avoids
// spending unbounded time on meshes with thousands of overlapping faces.
void fill(QImage &target,const Model &m,const QList<Vertex> &vertices,const Points &screen,
          const QImage &texture,const Sheet &state)
{
    const bool tint=state.weights && state.bone>=0;
    if (!tint && texture.isNull()) return;
    qint64 budget=64000000;
    const auto &is=m.indices;
    for (int i=0;i<is.size();i+=3) {
        int a=is[i],b=is[i+1],c=is[i+2];
        QPointF p=screen[a],u=screen[b]-p,v=screen[c]-p;
        double det=cross(u,v);
        if (std::abs(det)<1e-8) continue;
        auto limit=[](double x,int n){return int(qBound(0.,x,double(n)));};
        int left=limit(std::min({p.x(),screen[b].x(),screen[c].x()}),target.width());
        int right=limit(std::max({p.x(),screen[b].x(),screen[c].x()})+1,target.width());
        int top=limit(std::min({p.y(),screen[b].y(),screen[c].y()}),target.height());
        int bottom=limit(std::max({p.y(),screen[b].y(),screen[c].y()})+1,target.height());
        budget-=qint64(right-left)*(bottom-top);
        if (budget<0) throw pkg::Error("三角形覆盖过多，请缩小视图或关闭贴图。");
        const auto &va=vertices[a],&vb=vertices[b],&vc=vertices[c];
        const auto wa=weight(va,state.bone),wb=weight(vb,state.bone),wc=weight(vc,state.bone);
        for (int y=top;y<bottom;++y) {
            auto *line=reinterpret_cast<QRgb *>(target.scanLine(y));
            for (int x=left;x<right;++x) {
                const QPointF d=QPointF(x+.5,y+.5)-p;
                const double t=cross(d,v)/det, s=cross(u,d)/det, r=1-t-s;
                if (qMin(r,qMin(t,s))< -1.e-7) continue;
                int red=0,green=0,blue=0,alpha=0;
                if (!texture.isNull()) {
                    const int tx=limit((r*va.uv.x()+t*vb.uv.x()+s*vc.uv.x())*texture.width(),texture.width()-1);
                    const int ty=limit((r*va.uv.y()+t*vb.uv.y()+s*vc.uv.y())*texture.height(),texture.height()-1);
                    auto src=reinterpret_cast<const QRgb *>(texture.constScanLine(ty))[tx];
                    red=qRed(src);
                    green=qGreen(src);
                    blue=qBlue(src);
                    alpha=qAlpha(src);
                }
                if (tint) {
                    const QColor h=heat(r*wa+t*wb+s*wc);
                    const int mix=alpha/4;
                    red=(red*mix+h.red()*(255-mix))/255;
                    green=(green*mix+h.green()*(255-mix))/255;
                    blue=(blue*mix+h.blue()*(255-mix))/255;
                    alpha=235;
                }
                line[x]=qPremultiply(qRgba(red,green,blue,alpha));
            }
        }
    }
}

QImage paintSheet(const Model &m,const Theme &theme,const Sheet &sheet,const QImage &texture,
                  QSize size,double dpr,const QTransform &view,Points &joints,Points &vertices)
{
    const auto pose=m.pose(sheet.clip,sheet.frame);
    if (sheet.bone>=m.bones.size() || sheet.vertex>=m.count)
        throw pkg::Error("Selection outside puppet model");
    QList<Vertex> values;
    values.reserve(m.count);
    joints.clear();
    vertices.clear();
    for (const auto &joint : pose.joints) joints.append(view.map(xy(joint.map(QVector3D()))));
    Points physical;
    for (int i=0;i<m.count;++i) {
        const auto v=m.vertex(i);
        const QPointF pt=view.map(xy(sheet.clip<0 ? v.point : pose.deform(v)));
        if (!qIsFinite(pt.x()) || !qIsFinite(pt.y()) || std::abs(pt.x())>1e8 || std::abs(pt.y())>1e8)
            throw pkg::Error("顶点超出编辑显示范围。");
        values.append(v);
        vertices.append(pt);
        physical.append(pt*dpr);
    }

    QSize pixels=(QSizeF(size)*dpr).toSize();
    if (qint64(pixels.width())*pixels.height()>24000000) throw pkg::Error("网格视图尺寸超限。");
    QImage image(pixels,QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) throw pkg::Error("无法分配网格预览内存。");
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    fill(image,m,values,physical,texture,sheet);
    QPainter p(&image);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    QColor grid=theme.secondary;
    grid.setAlpha(32);
    p.setPen(grid);
    const QPointF zero=view.map(QPointF());
    const double unit=qAbs(view.m11());
    const double spacing=unit*std::pow(2.,std::round(std::log2(32./unit)));
    for (double x=std::fmod(zero.x(),spacing);x<size.width();x+=spacing)
        p.drawLine(QLineF(x,0,x,size.height()));
    for (double y=std::fmod(zero.y(),spacing);y<size.height();y+=spacing)
        p.drawLine(QLineF(0,y,size.width(),y));
    p.fillRect(QRect(QPoint(),size),theme.backdrop);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    if (sheet.wire) {
        const bool dark=theme.surface.lightness()<128;
        p.setPen(QPen(sheet.weights ? QColor(14,38,55,108) : dark ? QColor(127,200,232,150) :
                                                               QColor(25,79,108,150),.8));
        const auto &is=m.indices;
        for (int i=0;i<is.size();i+=3) {
            QPointF tri[]{vertices.at(is[i]),vertices.at(is[i+1]),vertices.at(is[i+2])};
            p.drawPolygon(tri,3);
        }
    }
    if (sheet.dots) {
        const double dot=m.count>1800 ? 1.4 : 2.5;
        p.setPen(QPen(QColor(22,42,58),.9));
        p.setBrush(QColor(203,232,247));
        for (const auto &pt : std::as_const(vertices)) p.drawEllipse(pt,dot,dot);
    }
    if (sheet.joints) {
        const QColor ink(23,41,55), bone(224,233,239), active(255,183,67);
        for (int i=0;i<m.bones.size();++i) {
            int parent=m.bones[i].parent;
            if (parent<0) continue;
            QPointF a=joints.at(parent),b=joints.at(i);
            if (QLineF(a,b).length()<1) continue;
            const auto normal=QLineF(a,b).normalVector().unitVector();
            const QPointF n=(normal.p2()-a)*qMin(6.,QLineF(a,b).length()*.12);
            const QPointF shoulder=.8*a+.2*b;
            p.setPen(QPen(ink,1.5));
            p.setBrush(i==sheet.bone ? active : bone);
            p.drawPolygon(QPolygonF{a,shoulder+n,b,shoulder-n});
        }
        for (int i=0;i<joints.size();++i) {
            const bool selected=i==sheet.bone;
            const auto &v=joints.at(i);
            p.setPen(QPen(ink,1.5));
            p.setBrush(selected ? active : bone);
            p.drawEllipse(v,5.,5.);
            if (selected) {
                p.setPen(QPen(active,2));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(v,8.,8.);
            }
        }
    }
    if (sheet.vertex>=0) {
        const auto v=vertices.at(sheet.vertex);
        p.setPen(QPen(QColor(42,42,42),1.4));
        p.setBrush(QColor(255,193,60));
        p.drawRect(QRectF(v-QPointF(4,4),QSizeF(8,8)));
    }
    p.end();
    return image;
}
} // namespace

Preview rigPreview(const scene::rig::Draft &draft,const QImage &texture,const QJsonObject &args)
{
    const auto &m=draft.model;
    const QSize size(args.value("width").toInt(800),args.value("height").toInt(600));
    const auto theme=Theme::create(args.value("theme").toString()=="light");
    Sheet sheet;
    sheet.clip=args.value("clip").toInt(-1);
    sheet.frame=args.value("frame").toInt();
    sheet.bone=args.value("bone").toInt(m.bones.isEmpty() ? -1 : 0);
    sheet.vertex=args.value("vertex").toInt(-1);
    sheet.weights=args.value("weights").toBool();
    if (sheet.weights && sheet.bone<0) throw pkg::Error("No weight map on an unskinned mesh");
    sheet.wire=args.value("wire").toBool(true);
    sheet.dots=sheet.vertex>=0;
    sheet.joints=args.value("joints").toBool(true);
    const auto area=bounds(m);
    const double mag=unit(size,area)*args.value("zoom").toDouble(1);
    const auto view=camera(size,area.center(),mag,{args.value("panX").toDouble(),args.value("panY").toDouble()});
    Points bones,points;
    const auto tex=args.value("texture").toBool(true) ? texture.convertToFormat(QImage::Format_ARGB32) : QImage();
    const auto image=paintSheet(m,theme,sheet,tex,size,1,view,bones,points);
    Obj meta{{"id",draft.id},{"clip",sheet.clip},{"frame",sheet.frame},{"scale",mag},
             {"offsetX",view.dx()},{"offsetY",view.dy()},{"texture",!tex.isNull()},
             {"reference","static mesh, single motion, base UV only. Use native preview for effects and mixing."}};
    return {image.convertToFormat(QImage::Format_RGBA8888),meta};
}

RigCanvas::RigCanvas(const Draft &draft,const QImage &texture,const Theme &theme)
    : current(draft),colors(theme),image(texture.convertToFormat(QImage::Format_ARGB32))
{
    setObjectName("rigCanvas");
    setAccessibleName("骨骼与变形网格");
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(280,224);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    if (draft.model.bones.isEmpty()) { bone=-1;mode=Mesh; }
    if (!draft.model.clips.isEmpty()) clip=draft.model.clips.constFirst().id;
    fit();
}

void RigCanvas::fit()
{
    cancel();
    const auto area=bounds(current.model);
    anchor=area.center();
    scale=unit(size(),area);
    zoom=1;
    pan={};
    render();
}

void RigCanvas::resizeEvent(QResizeEvent *)
{
    cancel();
    scale=unit(size(),bounds(current.model));
    render();
}

void RigCanvas::cancel()
{
    dragging=drawing=panning=false;
    stroke.clear();
    unsetCursor();
    update();
}

void RigCanvas::refresh()
{
    cancel();
    render();
}

void RigCanvas::render()
{
    auto next=current;
    try {
        if (dragging && down!=mouse) {
            const auto step=transform(mouse-down);
            if (arrange) next=arrange(step);
            else next.apply({step});
        }
        Sheet state;
        state.bone=bone;
        state.dots=mode==Mesh;
        state.weights=tint || mode==Paint;
        state.vertex=mode==Mesh || mode==Paint ? vertex : -1;
        state.wire=lines;
        state.joints=joints;
        if (mode==Frame || mode==Play) {
            state.frame=frame;
            state.clip=clip;
        }
        view=camera(size(),anchor,scale*zoom,pan);
        cache=paintSheet(next.model,colors,state,surface ? image : QImage(),size(),devicePixelRatioF(),
                         view,jointPoints,vertexPoints);
    } catch (const pkg::Error &e) {
        cache={};
        jointPoints.clear();
        vertexPoints.clear();
        if (report) report(QString::fromUtf8(e.what()));
    }
    update();
}

void RigCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (cache.isNull()) {
        p.fillRect(rect(),colors.backdrop);
        p.setPen(colors.secondary);
        p.drawText(rect(),Qt::AlignCenter,"当前姿态无法显示");
        return;
    }
    p.drawImage(QPointF(),cache);
    if (mode==Paint && (inside || drawing)) {
        p.setRenderHint(QPainter::Antialiasing);
        const qreal r=radius*scale*zoom;
        p.setPen(QPen(QColor(0,0,0,200),3));
        p.drawEllipse(mouse,r,r);
        p.setPen(QPen(Qt::white,1));
        p.drawEllipse(mouse,r,r);
        if (drawing) p.drawPolyline(stroke.constData(),int(stroke.size()));
    }
    if (hasFocus()) {
        p.setPen(colors.action);
        p.drawRect(rect().adjusted(0,0,-1,-1));
    }
}

QPointF RigCanvas::vertexPoint(int index) const { return vertexPoints.value(index); }
QPointF RigCanvas::jointPoint(int index) const { return jointPoints.value(index); }

Obj RigCanvas::transform(QPointF offset) const
{
    const auto &m=current.model;
    QPointF delta(offset.x()/(scale*zoom),-offset.y()/(scale*zoom));
    if (mode==Mesh) {
        const auto pos=xy(m.vertex(vertex).point)+delta;
        return {{"op","vertex"},{"index",vertex},{"x",pos.x()},{"y",pos.y()}};
    }
    const int parent=m.bones.at(bone).parent;
    if (parent>=0) {
        const auto pose=mode==Frame ? m.pose(clip,frame) : m.pose();
        const auto &t=pose.joints.at(parent);
        bool invertible=false;
        const auto inverse=QTransform(t(0,0),t(1,0),t(0,1),t(1,1),0,0).inverted(&invertible);
        if (!invertible) throw pkg::Error("父骨骼缩放为零，无法在画布上拖动。");
        delta=inverse.map(delta);
    }
    if (mode==Frame) {
        const auto old=m.sample(m.clip(clip),bone,frame);
        return {{"op","frame"},{"bone",bone},{"clip",clip},{"frame",frame},
                {"x",old[0]+delta.x()},{"y",old[1]+delta.y()}};
    }
    const auto base=m.bind(bone);
    return {{"op","bind"},{"bone",bone},{"follow",follow},{"x",base(0,3)+delta.x()},{"y",base(1,3)+delta.y()}};
}

void RigCanvas::nudge(QPointF delta)
{
    if (moving() || !change || (mode!=Mesh && mode!=Frame && mode!=Bind)) return;
    try { change(transform(delta*(scale*zoom))); }
    catch (const pkg::Error &e) { report(QString::fromUtf8(e.what())); }
}

void RigCanvas::keyPressEvent(QKeyEvent *e)
{
    if (e->key()==Qt::Key_Escape && moving()) {
        cancel();
        render();
        return;
    }
    switch (e->key()) {
    case Qt::Key_Left: nudge({-1,0}); break;
    case Qt::Key_Right: nudge({1,0}); break;
    case Qt::Key_Up: nudge({0,-1}); break;
    case Qt::Key_Down: nudge({0,1}); break;
    default: QWidget::keyPressEvent(e); break;
    }
}

void RigCanvas::mousePressEvent(QMouseEvent *e)
{
    if (moving()) return;
    setFocus();
    down=mouse=e->position();
    if (e->button()==Qt::RightButton) {
        panning=true;
        oldPan=pan;
        setCursor(Qt::ClosedHandCursor);
    } else if (e->button()==Qt::LeftButton && !cache.isNull() && mode!=Play) {
        if (mode==Paint) {
            stroke={mouse};
            drawing=true;
            update();
            return;
        }
        const bool mesh=mode==Mesh;
        if (!mesh && !joints) return;
        const auto &points=mesh ? vertexPoints : jointPoints;
        double best=mesh ? 10 : 13;
        int pick=-1;
        for (int i=0;i<points.size();++i) {
            const double d=QLineF(mouse,points.at(i)).length();
            if (d<best) { best=d;pick=i; }
        }
        if (pick<0) {
            if (place) place(view.inverted().map(mouse));
            return;
        }
        if (mesh) chooseVertex(pick);
        else chooseBone(pick);
        dragging=true;
        setCursor(Qt::SizeAllCursor);
    }
}

void RigCanvas::mouseMoveEvent(QMouseEvent *e)
{
    inside=true;
    mouse=e->position();
    if (panning) pan=oldPan+mouse-down;
    if (panning || dragging) render();
    if (drawing && QLineF(stroke.constLast(),mouse).length()>=2 && stroke.size()<4095) stroke.append(mouse);
    if (mode==Paint) update();
}

void RigCanvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (panning && e->button()==Qt::RightButton) {
        pan=oldPan+e->position()-down;
        cancel();
        render();
        return;
    }
    if (e->button()!=Qt::LeftButton || (!drawing && !dragging)) return;
    Obj op;
    try {
        if (dragging && QLineF(down,e->position()).length()>=1) op=transform(e->position()-down);
        if (drawing) {
            if (stroke.constLast()!=e->position()) stroke.append(e->position());
            QJsonArray points;
            auto inverse=view.inverted();
            for (const auto &p : std::as_const(stroke)) {
                const auto pos=inverse.map(p);
                points.append(Obj{{"x",pos.x()},{"y",pos.y()}});
            }
            op={{"op","paint"},{"bone",bone},{"strength",strength},{"radius",radius},{"points",points}};
        }
    } catch (const pkg::Error &err) { report(QString::fromUtf8(err.what())); }
    cancel();
    if (!op.isEmpty()) change(op);
    else render();
}

void RigCanvas::wheelEvent(QWheelEvent *e)
{
    if (moving()) {e->accept();return;}
    const double steps=e->angleDelta().y()/120.;
    if (e->modifiers()&Qt::ControlModifier) {
        const double newZoom=qBound(.05,zoom*std::pow(1.2,steps),64.);
        const auto relative=e->position()-QPointF(width()*.5,height()*.5);
        pan=relative-(relative-pan)*(newZoom/zoom);
        zoom=newZoom;
    } else if (e->modifiers()&Qt::AltModifier) pan.rx()+=steps*45;
    else pan.ry()+=steps*45;
    render();
    e->accept();
}

void RigCanvas::leaveEvent(QEvent *)
{
    inside=false;
    update();
}
} // namespace wpe::gui
