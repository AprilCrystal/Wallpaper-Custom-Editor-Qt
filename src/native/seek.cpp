// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "seek.h"
#include "scene/timeline.h"
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSet>
#include <QUuid>
#include <cmath>

namespace wpe {
namespace {
using pkg::Error;
constexpr double X0=.42, Spacing=.08, Y=.075;

QString color(QRgb rgb)
{
    return QString("%1 %2 %3").arg(qRed(rgb)/255.,0,'g',10).arg(qGreen(rgb)/255.,0,'g',10)
             .arg(qBlue(rgb)/255.,0,'g',10);
}

QJsonObject slider(double value,int start,int end)
{
    return {{"type","slider"},{"text","WPE"},{"min",start},{"max",end},{"value",value},
            {"fraction",true},{"precision",5}};
}

bool hit(const QImage &image,int i,QRgb expected)
{
    if (image.width()<160 || image.height()<90) return false;
    const int x=int((X0+i*Spacing)*image.width()),y=image.height()-1-int(Y*image.height());
    for (int iy=y-1;iy<=y+1;++iy)
        for (int ix=x-1;ix<=x+1;++ix)
            if ((image.pixel(ix,iy)&0xffffff)!=(expected&0xffffff)) return false;
    return true;
}

QString literal(const QString &text)
{
    const auto bytes=QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(bytes.mid(1,bytes.size()-2))
        .replace(QChar(0x2028),"\\u2028").replace(QChar(0x2029),"\\u2029");
}
} // namespace

TimelineSeek::TimelineSeek(const scene::Document &doc,const QJsonObject &request)
{
    if (!request.value("trusted").toBool()) throw Error("Explicitly trust the scene before playing it");
    const auto scene=doc.get({},"").toObject();
    const auto projection=scene.value("general").toObject().value("orthogonalprojection").toObject();
    sourceWidth=projection.value("width").toInt();
    sourceHeight=projection.value("height").toInt();
    if (sourceWidth<64 || sourceHeight<64 || sourceWidth>65536 || sourceHeight>65536 ||
        double(sourceWidth)/sourceHeight<.30 || double(sourceWidth)/sourceHeight>6.)
        throw Error("Seeking requires a known orthographic canvas with a supported aspect ratio");
    scene::timeline::Draft tracks(scene);
    draft=request.value("steps").toArray();
    if (!draft.isEmpty()) tracks.apply(draft);
    id=request.value("id").toInteger(-1);
    path=request.value("path").toString();
    const auto selected=tracks.describe({id,path});
    if (!selected.value("editable").toBool() || !selected.value("animated").toBool())
        throw Error("Choose a supported animation track");
    root=tracks.root({id,path}).second;
    const auto desc=tracks.describe({id,root});
    if (!desc.value("editable").toBool()) throw Error("Unsupported combined track");
    const auto o=scene::timeline::option(desc.value("animation").toObject());
    length=o.value("length").toInt();
    setPosition(request);
    name=o.value("name").toString();
    key="wpe"+QUuid::createUuid().toString(QUuid::Id128);
    if (name.isEmpty()) name=key;
    else {
        int names=0;
        for (const auto &item : tracks.targets(id,true))
            if (item.toObject().value("options").toObject().value("name")==name) ++names;
        if (names!=1 || name.size()>256 || name.contains(QChar::Null) || !name.isValidUtf16())
            throw Error("Ambiguous or invalid animation name on this layer");
    }
    const auto seq=key+"s",cursor=key+"t";
    controls={{seq,slider(1,-65535,65535)},{cursor,slider(position,0,length)}};
    auto randomColor=[] {
        auto *rng=QRandomGenerator::global();
        return qRgb(rng->bounded(32,224),rng->bounded(32,224),rng->bounded(32,224));
    };
    left=randomColor();
    do {right=randomColor();} while (left==right);

    // Read only the named layer animation. Never replace a user's script,
    // change the engine clock or reposition unrelated timelines.
    const auto logic=QStringLiteral(R"JS('use strict';
let previous = 0;
let settled = 0;
export function update(v) {
    const n = Math.round(engine.userProperties.@seq);
    const f = engine.userProperties.@cursor;
    shared.@key = 0;
    const layer = thisScene.getLayerByID('@id');
    if (!layer) return false;
    const a = layer.getAnimation(@label);
    if (!a) return false;
    a.pause();
    a.setFrame(f);
    if (previous !== n) { previous = n; settled = 0; }
    if (n <= 0 || !(Math.abs(a.getFrame()-f) < @epsilon)) return false;
    if (++settled < 3) return false;
    shared.@key = n;
    return true;
}
)JS").replace("@seq",seq).replace("@cursor",cursor).replace("@key",key)
     .replace("@id",QString::number(id)).replace("@epsilon",QString::number(qMax(.001,length*1e-7),'g',10))
     .replace("@label",literal(name));
    const auto visible="export function update(v) {return shared."+key+" > 0;}";
    const auto tagScript="export function update(v) {const n=Math.round(engine.userProperties."+seq+
        "); return new Vec3((n & 255)/255,((n >> 8) & 255)/255,227/255);}";
    QSet<qint64> used;
    for (const auto &obj : scene.value("objects").toArray()) used.insert(obj.toObject().value("id").toInteger());
    int next=1;
    for (int i=0;i<3;++i) {
        while (used.contains(next)) ++next;
        const auto origin=QString("%1 %2 0").arg(sourceWidth*(X0+i*Spacing)).arg(sourceHeight*Y);
        const auto size=QString("%1 %2").arg(qMax(3,qRound(.048*sourceWidth))).arg(qMax(3,qRound(.064*sourceHeight)));
        QJsonObject marker{{"name",key+QString::number(i)},{"id",next++},{"origin",origin},{"size",size},
                           {"image","models/util/solidlayer.json"},{"solid",true},{"castshadow",false},
                           {"copybackground",false},{"color",color(i==0 ? left : right)},
                           {"visible",QJsonObject{{"value",true},{"script",i==0 ? logic : visible}}}};
        if (i==1) marker.insert("color",QJsonObject{{"value","0 0 0"},{"script",tagScript}});
        markers.append(marker);
    }
}

void TimelineSeek::publish(scene::Document &doc,const QTemporaryDir &scratch) const
{
    doc.exportTimeline(scratch,draft,id,root,name,controls,markers);
}

bool TimelineSeek::matches(const QJsonObject &request) const
{
    return request.value("id").toInteger(-1)==id && request.value("path")==path &&
           request.value("steps").toArray()==draft && count<65535;
}

void TimelineSeek::setPosition(const QJsonObject &request)
{
    requested=request.value("frame").toDouble(-1);
    if (!std::isfinite(requested) || requested<0 || requested>length)
        throw Error("Seek frame must be within the animation duration");
    position=requested;
    // Explicit opt-in only. In tests at 40 fps, setFrame(30) could report
    // 30 yet draw frame 31. A tiny subframe offset avoided that discontinuity.
    if (request.value("stabilize").toBool() && position>0 && position<length && position==std::floor(position))
        position+=.0001;
}

QJsonObject TimelineSeek::requestFrame(const QJsonObject &request)
{
    setPosition(request);
    return {{key+"s",++count},{key+"t",position}};
}

QJsonObject TimelineSeek::hideReceipt() const {return {{key+"s",-count}};}
QRgb TimelineSeek::tag() const {return qRgb(count&255,(count>>8)&255,227);}

int TimelineSeek::receiptMask(const QImage &image) const
{
    return int(hit(image,0,left)) | int(hit(image,1,tag()))*2 | int(hit(image,2,right))*4;
}

QSize TimelineSeek::size() const
{
    const auto scale=qBound(qMax(320./sourceWidth,180./sourceHeight),qMin(960./sourceWidth,640./sourceHeight),
                            qMin(1920./sourceWidth,1080./sourceHeight));
    return {qRound(sourceWidth*scale),qRound(sourceHeight*scale)};
}

QJsonObject TimelineSeek::description() const
{
    return {{"id",id},{"path",path},{"rootPath",root},{"requestedFrame",requested},{"commandFrame",position},{"draft",!draft.isEmpty()},
            {"instrumentedCopy",true},{"receipt",count},{"frameConfirmed",true}};
}
} // namespace wpe
