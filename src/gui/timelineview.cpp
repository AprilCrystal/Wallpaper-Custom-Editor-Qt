// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "timelineview.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace wpe::gui {
namespace {
namespace tl=scene::timeline;
using Op=QJsonObject;

int frame(const Op &key) { return key.value("frame").toInt(); }
double number(const Op &key) { return key.value("value").toDouble(); }

QString decimal(double v)
{
    return QString::number(v,'g',6);
}

double step(double distance)
{
    const double magnitude=std::pow(10.,std::floor(std::log10(qMax(1.e-12,distance))));
    for (int multiple : {1,2,5}) if (magnitude*multiple>=distance) return magnitude*multiple;
    return magnitude*10;
}

int lowerFrame(const QJsonArray &keys,double f)
{
    int l=0,r=keys.size();
    while (l<r) {
        const int mid=(l+r)/2;
        if (frame(keys.at(mid).toObject())<f) l=mid+1;
        else r=mid;
    }
    return l;
}
} // namespace

TimelineView::TimelineView(const Theme &theme,QWidget *parent) : QWidget(parent),t(theme)
{
    setObjectName("timelineView");
    setAccessibleName("动画轨道与曲线");
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(448,270);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
}

double TimelineView::plotWidth() const {return qMax(12,width()-plotStart()-Gap);}
int TimelineView::splitY() const
{
    if (!curveVisible) return height();
    const int rows=qBound(3,int(lines.size()),9);
    return qMin(Header+rows*Row,qMax(Header+2*Row,height()/2));
}
int TimelineView::rowY(int i) const {return Header+Row/2+i*Row-scroll;}
int TimelineView::maxScroll() const {return qMax(0,int(lines.size())*Row+Header-splitY());}
int TimelineView::rowAt(double y) const
{
    if (y<Header || y>=splitY()) return -1;
    const int index=int((y-Header+scroll)/Row);
    return index<lines.size() ? index : -1;
}
QRectF TimelineView::graph() const {return {double(plotStart()),double(splitY()+Divider+13),plotWidth(),
                                           double(qMax(5,height()-splitY()-Divider-31))};}
double TimelineView::toX(double f) const {return plotStart()+(f-first)*scale;}
double TimelineView::toFrame(double x) const {return first+(x-plotStart())/scale;}
double TimelineView::toY(double n) const {return graph().bottom()-(n-low)*graph().height()/(high-low);}
double TimelineView::fromY(double y) const {return low+(graph().bottom()-y)*(high-low)/graph().height();}

int TimelineView::frameAt(double x,bool snap) const
{
    const double f=toFrame(x);
    int target=qBound(0,qRound(f),end);
    if (!snap || !snapping) return target;
    double nearest=6;
    for (int i=0;i<lines.size();++i) {
        const auto &keys=lines.at(i).keys;
        const int where=lowerFrame(keys,f);
        for (const auto j : {where-1,where}) {
            if (j<0 || j>=keys.size()) continue;
            const int n=frame(keys.at(j).toObject());
            const auto dist=qAbs(f-n)*scale;
            if (dist<nearest && !selected.contains({i,n})) { nearest=dist; target=n; }
        }
    }
    return target;
}

Op TimelineView::find(int index,double f) const
{
    if (index<0 || index>=lines.size()) return {};
    const auto &keys=lines.at(index).keys;
    const int i=lowerFrame(keys,f);
    if (i<keys.size() && frame(keys.at(i).toObject())==f) return keys.at(i).toObject();
    return {};
}
Op TimelineView::currentKey() const {return find(active,cursorFrame);}
double TimelineView::value() const
{
    if (active<0 || current().keys.isEmpty()) return 0;
    return tl::evaluate(current().keys,qBound(0.,cursorFrame,double(current().length)));
}
int TimelineView::neighbor(int f,int direction) const
{
    const auto &keys=current().keys;
    const int i=lowerFrame(keys,f)+direction;
    if (i<0 || i>=keys.size()) return f;
    return frame(keys.at(i).toObject());
}
QPointF TimelineView::keyPosition(int row,int f,bool curve) const
{
    return {toX(f),curve ? toY(number(find(row,f))) : double(rowY(row))};
}

QPointF TimelineView::handle(const Op &key,bool front) const
{
    const int f=frame(key),other=neighbor(f,front ? 1 : -1);
    const auto h=key.value(front ? "front" : "back").toObject();
    if (f==other || !h.value("enabled").toBool()) return {};
    return {toX(f+qAbs(other-f)*.5*h.value("x").toDouble()),toY(number(key)+h.value("y").toDouble())};
}
QPointF TimelineView::handlePosition(int f,bool front) const
{
    return handle(find(active,f),front);
}

void TimelineView::bounds()
{
    low=0;
    high=1;
    if (active<0 || current().keys.isEmpty()) return;
    low=high=number(current().keys.at(0).toObject());
    for (const auto &it : current().keys) {
        const auto k=it.toObject();
        const double v=number(k);
        low=qMin(low,v);
        high=qMax(high,v);
        for (auto side : {"back","front"}) {
            const auto h=k.value(side).toObject();
            if (!h.value("enabled").toBool()) continue;
            const auto y=v+h.value("y").toDouble();
            low=qMin(low,y);
            high=qMax(high,y);
        }
    }
    const auto extra=(high-low>1.e-10) ? (high-low)*.13 : qMax(1.,qAbs(high)*.1);
    low-=extra;
    high+=extra;
}

void TimelineView::display(qint64 layer,const QList<TimelineRow> &rows,int row,double f,bool reset)
{
    finish();
    bool same=layer==id && rows.size()==lines.size();
    for (int i=0;same && i<lines.size();++i)
        same=lines.at(i).path==rows.at(i).path && lines.at(i).axis==rows.at(i).axis;
    if (!same) {clipboard.clear(); selected.clear(); scroll=0;}
    id=layer;
    lines=rows;
    active=lines.isEmpty() ? -1 : qBound(0,row,int(lines.size())-1);
    end=1;
    for (const auto &l : lines) end=qMax(end,l.length);
    cursorFrame=qBound(0.,f,double(end));
    for (auto it=selected.begin();it!=selected.end();) {
        const auto k=find(it->first,it->second);
        if (k.isEmpty() || k.value("virtual").toBool()) it=selected.erase(it);
        else ++it;
    }
    const auto k=currentKey();
    if (selected.isEmpty() && !k.isEmpty() && !k.value("virtual").toBool())
        selected.insert({active,qRound(cursorFrame)});
    if (reset) autoFit=true;
    bounds();
    reveal();
    update();
}

void TimelineView::clamp()
{
    if (autoFit) scale=plotWidth()/end;
    else scale=qBound(plotWidth()/end,scale,qMax(160.,plotWidth()/end));
    first=qBound(0.,first,qMax(0.,end-plotWidth()/scale));
    scroll=qBound(0,scroll,maxScroll());
}

void TimelineView::reveal()
{
    clamp();
    if (cursorFrame<first) first=cursorFrame;
    if (cursorFrame>first+plotWidth()/scale) first=cursorFrame-plotWidth()/scale;
    if (active>=0) {
        if (rowY(active)<Header+Row/2) scroll=active*Row;
        if (rowY(active)>splitY()-Row/2) scroll=(active+1)*Row+Header-splitY();
    }
    clamp();
}

void TimelineView::notify()
{
    if (changed) changed();
    update();
}

void TimelineView::seek(double f,bool show)
{
    cursorFrame=qBound(0.,f,double(end));
    selected.clear();
    const auto k=currentKey();
    if (!k.isEmpty() && !k.value("virtual").toBool()) selected.insert({active,qRound(cursorFrame)});
    if (show) reveal();
    notify();
}

void TimelineView::previous(int direction)
{
    if (active<0) return;
    const auto &keys=current().keys;
    if (keys.isEmpty()) return;
    int i=lowerFrame(keys,cursorFrame);
    if (direction<0) --i;
    else if (i<keys.size() && frame(keys.at(i).toObject())<=cursorFrame) ++i;
    if (i>=0 && i<keys.size()) seek(frame(keys.at(i).toObject()));
}

void TimelineView::fit()
{
    autoFit=true;
    first=0;
    reveal();
    update();
}

void TimelineView::magnify(double factor,double x)
{
    if (x<plotStart()) x=qBound(double(plotStart()),toX(cursorFrame),plotStart()+plotWidth());
    const auto old=toFrame(x);
    autoFit=false;
    scale*=factor;
    clamp();
    first=old-(x-plotStart())/scale;
    clamp();
    update();
}

void TimelineView::setCurveVisible(bool on)
{
    curveVisible=on;
    reveal();
    update();
}

void TimelineView::resizeEvent(QResizeEvent *) { reveal(); }

QColor TimelineView::ink(int part) const
{
    if (!part) return t.action;
    const bool dark=t.surface.lightness()<128;
    if (part==1) return dark ? QColor("#a3c89c") : QColor("#457244");
    if (part==2) return dark ? QColor("#dec090") : QColor("#905c1b");
    return dark ? QColor("#cca6bc") : QColor("#84496f");
}

void TimelineView::diamond(QPainter &p,QPointF pos,int row,int f,bool ghost) const
{
    if (pos.x()<Legend || pos.x()>width()+8) return;
    bool on=selected.contains({row,f});
    const bool closing=lines.at(row).wrap && f==lines.at(row).length;
    const qreal side=on ? 6.5 : 5;
    const QColor color=ghost ? t.action : (on ? t.hint : ink(lines.at(row).axis));
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(closing ? t.control : color);
    p.setPen(QPen(closing ? color : t.backdrop,1.2));
    p.translate(pos);
    p.drawPolygon(QPolygonF{{0,-side},{side,0},{0,side},{-side,0}});
    p.restore();
}

void TimelineView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(),t.control);
    if (lines.isEmpty()) {
        p.setPen(t.secondary);
        p.drawText(rect().adjusted(18,18,-18,-18),Qt::AlignCenter|Qt::TextWordWrap,
                   locked ? "图层已锁定" : "为当前图层选择一个属性，点击「添加轨道」。");
        return;
    }
    p.fillRect(QRect(0,0,width(),Header),t.raised);
    p.setPen(t.primary);
    p.drawText(QRect(11,0,Legend-12,Header),Qt::AlignVCenter,"属性 / 分量");
    const auto middle=splitY();
    p.save();
    p.setClipRect(0,Header,width(),middle-Header);
    for (int i=scroll/Row;i<lines.size() && rowY(i)<middle+Row;++i) {
        const int y=rowY(i),top=y-Row/2;
        const auto &line=lines.at(i);
        p.fillRect(QRect(0,top,Legend,Row),i==active ? t.selection : t.raised);
        if (i==active) p.fillRect(QRect(Legend,top,width()-Legend,Row),t.hover);
        if (line.length<end) {
            const int x=qMax(int(Legend),qRound(toX(line.length)));
            if (x<width()) p.fillRect(QRect(x,top,width()-x,Row),t.surface);
        }
        p.fillRect(QRect(10,y-5,3,11),ink(line.axis));
        p.setPen(i==active ? t.accent : t.primary);
        p.drawText(QRect(20,top,Legend-26,Row),Qt::AlignVCenter,
                   fontMetrics().elidedText(line.title,Qt::ElideMiddle,Legend-26));
        p.setPen(t.line);
        p.drawLine(0,top+Row-1,width(),top+Row-1);
    }
    p.restore();
    p.setPen(t.line);
    p.drawLine(Legend,0,Legend,middle);
    p.drawLine(0,Header-1,width(),Header-1);

    p.save();
    p.setClipRect(Legend+1,0,width()-Legend-1,height());
    const int major=qMax(1,qRound(step((fontMetrics().horizontalAdvance(QString::number(end))+26)/scale)));
    const int tick=major>=5 && major%5==0 ? major/5 : major;
    for (int k=qMax(0,int(first/tick)*tick);k<=end && toX(k)<width()+2;k+=tick) {
        const int x=qRound(toX(k));
        p.setPen(t.border);
        p.drawLine(x,Header-(k%major==0 ? 8 : 4),x,Header-1);
        if (k%major) continue;
        p.setPen(t.secondary);
        const auto label=QString::number(k);
        const int half=fontMetrics().horizontalAdvance(label)/2;
        p.drawText(qBound(int(Legend)+2,x-half,width()-half*2-2),fontMetrics().ascent()+2,label);
        p.setPen(t.line);
        p.drawLine(x,Header,x,middle-1);
        if (curveVisible) p.drawLine(x,middle+Divider,x,height());
    }
    p.setClipRect(Legend+1,Header,width()-Legend-1,middle-Header);
    for (int i=scroll/Row;i<lines.size() && rowY(i)<middle+Row;++i) {
        const auto &keys=lines.at(i).keys;
        if (keys.size()>1) {
            p.setPen(QPen(t.border,1));
            p.drawLine(QPointF(qMax(double(Legend),toX(frame(keys.first().toObject()))),rowY(i)),
                       QPointF(qMin(double(width()),toX(frame(keys.last().toObject()))),rowY(i)));
        }
        for (int j=lowerFrame(keys,toFrame(Legend));j<keys.size();++j) {
            const int f=frame(keys.at(j).toObject());
            if (toX(f)>width()+7) break;
            diamond(p,{toX(f),double(rowY(i))},i,f);
        }
    }
    if (gesture==KeyDrag && offset)
        for (const auto &[r,f] : std::as_const(selected)) diamond(p,keyPosition(r,f+offset),r,f,true);
    if (gesture==Box) {
        auto fill=t.action;
        fill.setAlpha(35);
        p.fillRect(QRectF(start,mouse).normalized(),fill);
        p.setPen(QPen(t.action,1,Qt::DashLine));
        p.drawRect(QRectF(start,mouse).normalized());
    }
    if (maxScroll()>0) {
        const auto h=middle-Header;
        const auto thumb=qMax(16,h*h/(h+maxScroll()));
        p.fillRect(width()-5,Header+scroll*(h-thumb)/maxScroll(),4,thumb,t.border);
    }
    p.restore();
    if (curveVisible) paintCurve(p);
    const int x=qRound(toX(gesture==KeyDrag ? baseFrame+offset : cursorFrame));
    if (x>=Legend && x<width()) {
        const QColor cursor=t.surface.lightness()<128 ? QColor("#edaf71") : QColor("#b54922");
        p.setPen(QPen(cursor,1));
        p.drawLine(x,Header-5,x,middle);
        if (curveVisible) p.drawLine(x,middle+Divider,x,height());
        p.setBrush(cursor);
        p.drawPolygon(QPolygon{{x-5,Header-9},{x+5,Header-9},{x,Header-3}});
    }
    if (hasFocus()) {
        p.setPen(t.action);
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0,0,-1,-1));
    }
}

void TimelineView::paintCurve(QPainter &p)
{
    p.save();
    const int header=splitY();
    p.fillRect(0,header,width(),Divider,t.raised);
    p.setPen(t.line);
    p.drawLine(0,header,width(),header);
    p.drawLine(0,header+Divider-1,width(),header+Divider-1);
    p.drawLine(Legend,header+Divider,Legend,height());
    p.setPen(t.primary);
    p.drawText(QRect(11,header,Legend-18,Divider),Qt::AlignVCenter,"数值曲线");
    const auto &line=current();
    p.setPen(ink(line.axis));
    const auto title=line.title+(line.relative ? "    相对值" : "")+"    "+decimal(value());
    p.drawText(QRect(plotStart(),header,width()-plotStart()-10,Divider),Qt::AlignVCenter,
               fontMetrics().elidedText(title,Qt::ElideRight,width()-plotStart()-10));
    const auto dy=step((high-low)*qMax(24,fontMetrics().height()+6)/graph().height());
    for (double n=std::ceil(low/dy)*dy;n<=high && n+dy>n;n+=dy) {
        const int y=qRound(toY(n));
        const auto label=decimal(qAbs(n)<dy*1.e-7 ? 0. : n);
        p.setPen(t.secondary);
        p.drawText(QRect(6,y-12,Legend-18,24),Qt::AlignRight|Qt::AlignVCenter,label);
        p.setPen(label=="0" ? t.border : t.line);
        p.drawLine(Legend+1,y,width(),y);
    }
    p.setClipRect(Legend+1,header+Divider,width()-Legend-1,height()-header-Divider);
    if (line.keys.isEmpty()) { p.restore(); return; }
    auto keys=line.keys;
    if (!handleEdit.isEmpty()) {
        const int at=lowerFrame(keys,cursorFrame);
        auto key=keys.at(at).toObject();
        for (auto side : {"back","front"})
            if (handleEdit.contains(side)) key.insert(side,handleEdit.value(side));
        keys.replace(at,key);
    }
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    const auto last=qMin(double(line.length),toFrame(width()));
    if (last>=first) {
        path.moveTo(toX(first),toY(tl::evaluate(keys,first)));
        for (int x=plotStart()+1;x<toX(last);++x)
            path.lineTo(x,toY(tl::evaluate(keys,qBound(0.,toFrame(x),last))));
        path.lineTo(toX(last),toY(tl::evaluate(keys,last)));
        p.setPen(QPen(ink(line.axis),1.8));
        p.drawPath(path);
    }
    for (int i=lowerFrame(keys,toFrame(Legend));i<keys.size();++i) {
        const auto key=keys.at(i).toObject();
        const auto f=frame(key);
        if (toX(f)>width()+8) break;
        const QPointF center(toX(f),toY(number(key)));
        if (cursorFrame==f && !key.value("virtual").toBool()) {
            for (bool front : {false,true}) {
                const auto at=handle(key,front);
                if (at.isNull()) continue;
                p.setPen(QPen(t.secondary,1));
                p.drawLine(center,at);
                p.setBrush(t.control);
                p.setPen(QPen(ink(line.axis),1.6));
                p.drawEllipse(at,4.3,4.3);
            }
        }
        diamond(p,center,active,f);
    }
    if (gesture==KeyDrag && changeValue)
        diamond(p,{toX(baseFrame+offset),toY(draggedValue)},active,baseFrame,true);
    p.restore();
}

bool TimelineView::send(const QJsonArray &ops)
{
    if (locked || !edit || ops.isEmpty()) return false;
    return edit(ops,cursorFrame,selected);
}

void TimelineView::removeSelection()
{
    moveSelection(selected,0,"delete");
}

void TimelineView::copySelection()
{
    if (selected.isEmpty()) return;
    clipboard.clear();
    for (const auto &key : std::as_const(selected)) clipboard.insert(key,find(key.first,key.second));
    notify();
    if (message && !clipboard.isEmpty()) message(QString("已复制 %1 个关键帧，移动游标后按 Ctrl+V").arg(clipboard.size()));
}

void TimelineView::pasteSelection()
{
    if (clipboard.isEmpty() || locked || !edit) return;
    int origin=tl::MaxLength;
    for (auto i=clipboard.cbegin();i!=clipboard.cend();++i) origin=qMin(origin,i.key().second);
    const int by=qRound(cursorFrame)-origin;
    QMap<QString,QJsonArray> groups;
    QSet<Key> target;
    for (auto i=clipboard.cbegin();i!=clipboard.cend();++i) {
        const auto [r,f]=i.key();
        const auto &row=lines.at(r);
        groups[row.path].append(Op{{"channel",row.axis},{"frame",f+by},{"snapshot",i.value()}});
        target.insert({r,f+by});
    }
    QJsonArray steps;
    for (auto i=groups.cbegin();i!=groups.cend();++i)
        steps.append(Op{{"op","paste"},{"id",id},{"path",i.key()},{"keys",i.value()}});
    edit(steps,qRound(cursorFrame),target);
}

void TimelineView::nudge(int frames)
{
    if (!selected.isEmpty()) moveSelection(selected,frames,"move");
    else seek(cursorFrame+frames);
}

void TimelineView::moveSelection(const QSet<Key> &which,int by,const QString &operation,std::optional<double> v)
{
    if (which.isEmpty() || locked) return;
    QMap<QString,QJsonArray> groups;
    QSet<Key> target;
    for (const auto &[r,f] : which) {
        const auto &row=lines.at(r);
        groups[row.path].append(Op{{"channel",row.axis},{"frame",f}});
        if (operation!="delete") target.insert({r,f+by});
    }
    QJsonArray steps;
    if (operation=="delete" || by!=0) {
        for (auto i=groups.constBegin();i!=groups.constEnd();++i) {
            Op command{{"op",operation},{"id",id},{"path",i.key()},{"keys",i.value()}};
            if (operation!="delete") command.insert("offset",by);
            steps.append(command);
        }
    }
    if (v && which.size()==1)
        steps.append(Op{{"op","key"},{"id",id},{"path",current().path},{"channel",current().axis},
                        {"frame",which.begin()->second+by},{"value",*v}});
    if (steps.isEmpty()) return;
    if (edit) edit(steps,cursorFrame+(operation=="move" ? by : 0),target);
    update();
}

void TimelineView::restoreSelection(const QSet<Key> &keys)
{
    selected.clear();
    for (const auto &[row,frame] : keys) {
        if (row<0 || row>=lines.size()) continue;
        const auto key=find(row,frame);
        if (!key.isEmpty() && !key.value("virtual").toBool()) selected.insert({row,frame});
    }
    notify();
}

void TimelineView::finish()
{
    gesture=None;
    offset=0;
    changeValue=false;
    handleEdit={};
    original.clear();
    unsetCursor();
    update();
}

void TimelineView::mousePressEvent(QMouseEvent *e)
{
    if (active<0) return;
    setFocus(Qt::MouseFocusReason);
    finish();
    mouse=start=e->position();
    if (e->button()==Qt::RightButton) {
        gesture=Pan;
        initialTime=first;
        initialScroll=scroll;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button()!=Qt::LeftButton) return;
    if (start.y()<Header && start.x()>=Legend) {
        gesture=Scrub;
        seek(frameAt(start.x()),false);
        return;
    }
    const bool curve=curveVisible && start.y()>=splitY()+Divider;
    const int row=curve ? active : rowAt(start.y());
    if (row<0) return;
    if (curve && !locked) {
        const auto key=currentKey();
        if (!key.isEmpty() && !key.value("virtual").toBool()) {
            for (bool front : {true,false}) {
                const auto pos=handle(key,front);
                if (!pos.isNull() && QLineF(pos,start).length()<=7) {
                    gesture=Handle;
                    outgoing=front;
                    setCursor(Qt::CrossCursor);
                    return;
                }
            }
        }
    }
    const auto &line=lines.at(row);
    const auto &keys=line.keys;
    const bool multi=e->modifiers().testFlag(Qt::ControlModifier);
    int hitFrame=-1;
    if (start.x()>=Legend) {
        double best=9;
        const int i=lowerFrame(keys,toFrame(start.x()-9));
        for (int j=i;j<keys.size();++j) {
            const auto k=keys.at(j).toObject();
            const int f=frame(k);
            if (toX(f)>start.x()+9) break;
            const double distance=QLineF(start,keyPosition(row,f,curve)).length();
            if (distance<best) { best=distance; hitFrame=f; }
        }
    }
    if (active!=row) { active=row; bounds(); }
    if (hitFrame>=0) {
        const Key ref{row,hitFrame};
        cursorFrame=baseFrame=hitFrame;
        if (multi && selected.contains(ref)) selected.remove(ref);
        else {
            if (!multi && !selected.contains(ref)) selected.clear();
            if (!find(row,hitFrame).value("virtual").toBool()) {
                selected.insert(ref);
                if (!locked) {
                    gesture=KeyDrag;
                    changeValue=curve && selected.size()==1;
                    draggedValue=number(currentKey());
                }
            }
        }
    } else {
        if (!multi) selected.clear();
        if (start.x()>=Legend) {
            cursorFrame=frameAt(start.x());
            if (!curve) { gesture=Box; original=selected; }
            else gesture=Scrub;
        } else {
            cursorFrame=qMin(cursorFrame,double(line.length));
            if (!currentKey().isEmpty() && !currentKey().value("virtual").toBool())
                selected.insert({row,qRound(cursorFrame)});
        }
    }
    notify();
}

void TimelineView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (active<0 || e->button()!=Qt::LeftButton || locked || e->position().x()<Legend) return;
    const bool curve=curveVisible && e->position().y()>=splitY()+Divider;
    const int row=curve ? active : rowAt(e->position().y());
    if (row<0) return;
    finish();
    active=row;
    bounds();
    const auto &line=current();
    int f=frameAt(e->position().x());
    if (f>=line.length+1-int(line.wrap)) return;
    if (!find(row,f).isEmpty()) { seek(f); return; }
    cursorFrame=f;
    selected={{row,f}};
    const double v=curve ? fromY(e->position().y()) : value();
    if (!send({Op{{"op","key"},{"id",id},{"path",line.path},{"channel",line.axis},{"frame",f},{"value",v}}}))
        selected.clear();
    notify();
}

void TimelineView::updateHandle(const QPointF &pos)
{
    const auto key=currentKey();
    const int f=frame(key);
    const int sign=outgoing ? 1 : -1;
    const auto dist=qAbs(neighbor(f,sign)-f);
    if (!dist) return;
    const double x=qBound(.01,sign*(toFrame(pos.x())-f)*2/dist,1.);
    const double y=fromY(pos.y())-number(key);
    const auto currentSide=outgoing ? "front" : "back",other=outgoing ? "back" : "front";
    handleEdit={{"op","key"},{"id",id},{"path",current().path},{"channel",current().axis},{"frame",f},
                {currentSide,Op{{"x",x*sign},{"y",y},{"enabled",true}}}};
    // Mirror in frame/value coordinates, accounting for unequal key spacing.
    const double otherDist=qAbs(neighbor(f,-sign)-f);
    const auto prev=key.value(other).toObject();
    if (key.value("lockangle").toBool() && prev.value("enabled").toBool() && otherDist>0) {
        const double wanted=key.value("locklength").toBool() ? x*dist/otherDist : qAbs(prev.value("x").toDouble());
        const double ox=qBound(.01,wanted,1.);
        handleEdit.insert(other,Op{{"x",-sign*ox},{"y",-y*ox*otherDist/(x*dist)},{"enabled",true}});
    }
}

void TimelineView::mouseMoveEvent(QMouseEvent *e)
{
    if (active<0) return;
    mouse=e->position();
    if (gesture==None) {
        const int i=rowAt(mouse.y());
        if (i>=0 && mouse.x()<Legend)
            setToolTip(lines.at(i).path.toHtmlEscaped()+" · "+tl::channel(lines.at(i).axis));
        else if (!toolTip().isEmpty()) setToolTip({});
        return;
    }
    const auto delta=mouse-start;
    if (gesture==Pan) {
        first=initialTime-delta.x()/scale;
        scroll=initialScroll-qRound(delta.y());
        clamp();
    } else if (gesture==Scrub) seek(frameAt(mouse.x()),false);
    else if (gesture==Box) {
        const auto box=QRectF(start,mouse).normalized();
        selected=original;
        if (delta.manhattanLength()>3) {
            for (int r=scroll/Row;r<lines.size() && rowY(r)<splitY();++r) {
                if (rowY(r)<box.top() || rowY(r)>box.bottom()) continue;
                const auto &keys=lines.at(r).keys;
                for (int i=lowerFrame(keys,toFrame(box.left()));i<keys.size();++i) {
                    const auto key=keys.at(i).toObject();
                    const auto f=frame(key);
                    if (toX(f)>box.right()) break;
                    if (!key.value("virtual").toBool()) selected.insert({r,f});
                }
            }
            notify();
        }
    } else if (gesture==KeyDrag) {
        if (delta.manhattanLength()>=3) {
            setCursor(Qt::SizeAllCursor);
            offset=frameAt(toX(baseFrame)+delta.x(),!e->modifiers().testFlag(Qt::ShiftModifier))-baseFrame;
            if (changeValue)
                draggedValue=number(currentKey())-delta.y()*(high-low)/graph().height();
        }
    } else if (gesture==Handle) updateHandle(mouse);
    update();
}

void TimelineView::mouseReleaseEvent(QMouseEvent *e)
{
    if ((gesture==Pan)!=(e->button()==Qt::RightButton)) return;
    const auto old=gesture;
    const auto by=offset;
    const auto handle=handleEdit;
    const auto v=changeValue && qAbs(draggedValue-number(currentKey()))>1e-12 ?
        std::optional<double>(draggedValue) : std::nullopt;
    finish();
    if (old==KeyDrag && (by || v)) moveSelection(selected,by,"move",v);
    if (old==Handle && !handle.isEmpty()) send({handle});
}

void TimelineView::focusOutEvent(QFocusEvent *e)
{
    finish();
    QWidget::focusOutEvent(e);
}

void TimelineView::keyPressEvent(QKeyEvent *e)
{
    if (e->key()==Qt::Key_Escape && gesture!=None) {finish(); return;}
    if (active<0 || gesture!=None) return QWidget::keyPressEvent(e);
    if (e->matches(QKeySequence::Copy)) return copySelection();
    if (e->matches(QKeySequence::Cut) && !locked) {copySelection(); return removeSelection();}
    if (e->matches(QKeySequence::Paste)) return pasteSelection();
    if (e->matches(QKeySequence::SelectAll)) {
        selected.clear();
        for (int i=0;i<lines.size();++i) for (const auto &k : lines.at(i).keys)
            if (!k.toObject().value("virtual").toBool()) selected.insert({i,frame(k.toObject())});
        return notify();
    }
    if (e->key()==Qt::Key_Delete || e->key()==Qt::Key_Backspace) return removeSelection();
    if (e->key()==Qt::Key_Left || e->key()==Qt::Key_Right) {
        const int d=e->key()==Qt::Key_Left ? -1 : 1;
        if (e->modifiers().testFlag(Qt::ShiftModifier)) return previous(d);
        return nudge(d);
    }
    if (e->key()==Qt::Key_Up || e->key()==Qt::Key_Down) {
        active=qBound(0,active+(e->key()==Qt::Key_Up ? -1 : 1),int(lines.size())-1);
        bounds();
        return seek(cursorFrame);
    }
    if (e->key()==Qt::Key_Home) return seek(0);
    if (e->key()==Qt::Key_End) return seek(current().length);
    QWidget::keyPressEvent(e);
}

void TimelineView::wheelEvent(QWheelEvent *e)
{
    if (gesture!=None) return;
    const double steps=e->angleDelta().y()/120.;
    if (e->modifiers().testFlag(Qt::ControlModifier)) magnify(std::pow(1.2,steps),e->position().x());
    else {
        if (e->modifiers().testFlag(Qt::AltModifier) || e->angleDelta().x())
            first-=(e->angleDelta().x() ? e->angleDelta().x()/120. : steps)*54/scale;
        else scroll-=qRound(steps*Row*2);
        clamp();
        update();
    }
    e->accept();
}
} // namespace wpe::gui
