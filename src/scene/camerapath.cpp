// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "camerapath.h"
#include "assets.h"
#include "authoring.h"
#include "timeline.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <utility>

namespace wpe::scene::camera {
using pkg::Error;
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;

void require(bool ok,const QString &message)
{
    if (!ok) throw Error(message);
}

QJsonValue plainValue(const QJsonValue &value)
{
    return value.isObject() ? value.toObject().value("value") : value;
}

int integer(const QJsonValue &value,int lo,int hi,const QString &name)
{
    const int n=value.toInt(lo-1);
    require(n>=lo && n<=hi,"Invalid camera path "+name);
    return n;
}

double number(const QJsonValue &value,double lo,double hi,const QString &name)
{
    const double n=value.toDouble();
    require(value.isDouble() && std::isfinite(n) && n>=lo && n<=hi,"Invalid camera path "+name);
    return n;
}

void fields(const Obj &step,const QStringList &allowed)
{
    for (auto it=step.begin();it!=step.end();++it)
        require(it.key()=="op" || allowed.contains(it.key()),"Unexpected camera path field: "+it.key());
}

QByteArray compact(const Obj &data)
{
    const auto out=QJsonDocument(data).toJson(QJsonDocument::Compact);
    require(out.size()<=MaxBytes,"Camera path file exceeds 8 MiB");
    return out;
}

QString hash(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

QString nameOf(const QJsonValue &input)
{
    const auto name=input.toString();
    require(!name.trimmed().isEmpty() && name.size()<=256 && !name.contains(QChar::Null),"Invalid camera path name");
    return name;
}

Arr line(double a,double b,int length)
{
    return {timeline::upsertKey({},{{"value",a}},0),timeline::upsertKey({},{{"value",b}},length)};
}

Obj vector(double x,double y,double z,int length)
{
    return {{"c0",line(x,x,length)},{"c1",line(y,y,length)},{"c2",line(z,z,length)}};
}

Arr curve(const Obj &clip,const QString &channel)
{
    if (channel=="zoom") return clip.value("zoom").toArray();
    return clip.value("eye").toObject().value(channel=="x" ? "c0" : "c1").toArray();
}

void setCurve(Obj &clip,const QString &channel,const Arr &values)
{
    if (channel=="zoom") {
        clip.insert("zoom",values);
        return;
    }
    for (const auto field : {"eye","center"}) {
        auto v=clip.value(field).toObject();
        v.insert(channel=="x" ? "c0" : "c1",values);
        clip.insert(field,v);
    }
}

void checkRange(const Arr &keys,double lo,double hi,const QString &field)
{
    for (const auto &key : keys) {
        const auto point=key.toObject();
        const auto v=number(point.value("value"),lo,hi,field);
        // Reject handles that can propel a newly edited zoom through zero.
        for (const auto side : {"front","back"}) {
            const auto handle=point.value(side).toObject();
            if (handle.value("enabled").toBool()) number(v+handle.value("y").toDouble(),lo,hi,field);
        }
    }
}

void checkClip(const Obj &clip)
{
    require(!clip.contains("transforms"),"Legacy timestamp path is read-only");
    require(!clip.contains("visible") || clip.value("visible").isBool(),"Bound path visibility");
    require(!clip.contains("name") || clip.value("name").isString(),"Invalid path name");
    const auto options=clip.value("options").toObject();
    require(options.value("mode")=="single" || options.value("mode")=="loop","Unknown camera path mode");
    require(!options.value("wraploop").toBool() &&
            (!clip.contains("relative") || clip.value("relative")==false),
            "Relative or wrapped path is read-only");
    require(!options.contains("cameramode") || options.value("cameramode")=="fly","Unknown camera path type");
    for (const auto &field : {"eye","center","up"}) {
        const auto v=clip.value(field).toObject();
        require(!v.value("relative").toBool(),"Relative camera vectors are read-only");
        auto track=v;
        track.insert("options",options);
        timeline::validateCurve(track,3);
    }
    // Never flatten a 3D target or overwrite a separate aim curve. Only
    // update XY together when both stored channels are exactly identical.
    const auto eye=clip.value("eye").toObject(),center=clip.value("center").toObject();
    for (const auto axis : {"c0","c1"}) {
        require(eye.value(axis)==center.value(axis),"Separate camera target is read-only");
        checkRange(eye.value(axis).toArray(),-1.e7,1.e7,"offset");
    }
    for (const auto field : {"zoom","fov"}) {
        const auto data=clip.value(field);
        if (data.isNull() || data.isUndefined() || (data.isArray() && data.toArray().isEmpty())) {
            require(QString(field)=="fov","Missing zoom curve");
            continue;
        }
        timeline::validateCurve({{"options",options},{"c0",data}},1);
        if (QString(field)=="zoom") checkRange(data.toArray(),.01,100,"zoom");
        else checkRange(data.toArray(),1,179,"fov");
    }
}

int nextId(const Arr &items)
{
    QSet<int> used;
    for (const auto &v : items) used.insert(v.toObject().value("id").toInt());
    for (int i=1;;++i) if (!used.contains(i)) return i;
}

Obj create(const Obj &layer,const Obj &step,int id)
{
    const auto origin=timeline::components(plainValue(layer.value("origin")));
    const auto x=origin.at(0).toDouble(),y=origin.at(1).toDouble(),z=origin.at(2).toDouble(500);
    const auto zoom=plainValue(layer.value("zoom")).toDouble(1);
    const auto fov=plainValue(layer.value("fov")).toDouble(50);
    const int length=step.contains("length") ?
        integer(step.value("length"),1,timeline::MaxLength,"length") : 60;
    Obj result{{"id",id},{"name",QString("Path %1").arg(id)},{"visible",true},
               {"options",Obj{{"fps",30},{"length",length},{"mode","single"},
                              {"cameramode","fly"},{"wraploop",false}}},
               {"eye",vector(x,y,z,length)},{"center",vector(x,y,z-500,length)},
               {"up",vector(0,1,0,length)},{"zoom",line(zoom,zoom,length)},{"fov",line(fov,fov,length)}};
    return result;
}

Arr retime(Arr input,int oldLength,int newLength)
{
    int last=-1;
    for (int i=0;i<input.size();++i) {
        auto key=input.at(i).toObject();
        const auto frame=qRound(key.value("frame").toInt()*double(newLength)/oldLength);
        require(frame>last,"Shortening this path would merge camera keys");
        key.insert("frame",frame);
        input.replace(i,key);
        last=frame;
    }
    return input;
}

void configure(Obj &clip,const Obj &step)
{
    if (step.contains("name")) clip["name"]=nameOf(step.value("name"));
    if (step.contains("visible")) {
        require(step.value("visible").isBool(),"Invalid camera path visibility");
        clip["visible"]=step.value("visible");
    }
    auto o=clip.value("options").toObject();
    if (step.contains("fps")) o["fps"]=integer(step.value("fps"),1,timeline::MaxFps,"fps");
    if (step.contains("mode")) o["mode"]=step.value("mode");
    if (step.contains("length")) {
        const int before=o.value("length").toInt();
        const int length=integer(step.value("length"),1,timeline::MaxLength,"length");
        if (before!=length) {
            const auto events=o.value("events");
            require(events.isUndefined() || events.isNull() || (events.isArray() && events.toArray().isEmpty()),
                    "Cannot retime a camera path with events");
            for (const auto field : {"eye","center","up"}) {
                auto v=clip.value(field).toObject();
                for (const auto axis : {"c0","c1","c2"})
                    v[axis]=retime(v.value(axis).toArray(),before,length);
                clip[field]=v;
            }
            for (const auto field : {"zoom","fov"})
                if (clip.value(field).isArray()) clip[field]=retime(clip.value(field).toArray(),before,length);
            o["length"]=length;
        }
    }
    clip["options"]=o;
}

int position(const Arr &values,int frame)
{
    int lo=0,hi=int(values.size());
    while (lo<hi) {
        const int mid=(lo+hi)/2;
        if (values.at(mid).toObject().value("frame").toInt()<frame) lo=mid+1;
        else hi=mid;
    }
    return lo;
}

void changeKeys(Obj &clip,const Obj &step,const QString &op)
{
    const int end=clip.value("options").toObject().value("length").toInt();
    const int frame=integer(step.value("frame"),0,end,"frame");
    const int to=op=="moveKey" ? integer(step.value("to"),0,end,"target frame") : frame;
    const auto interpolation=step.value("interpolation");
    if (op=="key") {
        fields(step,{"index","frame","x","y","zoom","interpolation"});
        require(interpolation.isUndefined() || interpolation=="linear" ||
                interpolation=="smooth" || interpolation=="step","Unknown camera key interpolation");
    } else if (op=="moveKey") fields(step,{"index","frame","to"});
    else fields(step,{"index","frame"});
    bool touched=false;
    for (const auto axis : {"x","y","zoom"}) {
        auto list=curve(clip,axis);
        const int pos=position(list,frame);
        auto item=pos<list.size() ? list.at(pos).toObject() : Obj{};
        const bool exists=pos<list.size() && item.value("frame").toInt()==frame;
        if (op=="key") {
            if (!step.contains(axis)) continue;
            Obj value{{"value",step.value(axis)}};
            if (!interpolation.isUndefined()) value.insert("interpolation",interpolation);
            item=timeline::upsertKey(exists ? item : Obj{},value,frame);
            if (exists) list.replace(pos,item);
            else list.insert(pos,item);
        } else {
            if (!exists) continue;
            list.removeAt(pos);
            if (op=="moveKey") {
                const int dest=position(list,to);
                require(dest==list.size() || list.at(dest).toObject().value("frame").toInt()!=to,
                        "Camera key already exists at destination");
                item["frame"]=to;
                list.insert(dest,item);
            } else require(!list.isEmpty(),"Cannot remove the last key of a camera curve");
        }
        setCurve(clip,axis,list);
        touched=true;
    }
    require(touched,"No matching camera key");
}

void modify(Arr &paths,QString &mode,const Obj &layer,const Obj &step)
{
    const auto op=step.value("op").toString();
    if (op=="queue") {
        fields(step,{"queue"});
        mode=step.value("queue").toString();
        require(mode=="random" || mode=="sequential","Invalid camera queue");
        return;
    }
    if (op=="create" || op=="duplicate")
        require(paths.size()<MaxPaths,"Camera path limit reached");
    if (op=="create") {
        fields(step,{"name","visible","fps","mode","length"});
        auto clip=create(layer,step,nextId(paths));
        configure(clip,step);
        checkClip(clip);
        paths.append(clip);
        return;
    }
    const int index=integer(step.value("index"),0,paths.size()-1,"index");
    auto clip=paths.at(index).toObject();
    if (op=="move") {
        fields(step,{"index","to"});
        const int to=integer(step.value("to"),0,paths.size()-1,"destination");
        paths.removeAt(index);
        paths.insert(to,clip);
    } else if (op=="remove") {
        fields(step,{"index"});
        paths.removeAt(index);
    } else if (op=="duplicate") {
        fields(step,{"index","name"});
        clip["id"]=nextId(paths);
        clip["name"]=nameOf(step.contains("name") ? step.value("name") :
                            QJsonValue(clip.value("name").toString()+" (2)"));
        paths.insert(index+1,clip);
    } else {
        if (op=="options") {
            fields(step,{"index","name","visible","fps","mode","length"});
            configure(clip,step);
        } else if (op=="key" || op=="moveKey" || op=="removeKey") {
            changeKeys(clip,step,op);
        } else throw Error("Unknown camera path operation");
        checkClip(clip);
        paths.replace(index,clip);
    }
}

QString resource(Document &doc,qint64 id,const QByteArray &bytes,QMap<QString,QByteArray> &files)
{
    // Keep previous payloads intact, including a file still used by a duplicate
    // camera. Reuse an identical earlier version without appending a second copy.
    const auto base="scripts/camera_paths_"+QString::number(id)+"_"+hash(bytes).left(24);
    const auto file=base+".json";
    for (const auto &e : doc.assets().entries()) {
        if (e.path.compare(file,Qt::CaseInsensitive)!=0) continue;
        require(e.path==file && doc.assets().readEntry(file,MaxBytes)==bytes,"Camera path resource collision");
        return file;
    }
    files.insert(file,bytes);
    return file;
}

} // namespace

QJsonObject open(Document &doc,ObjectId id,const QString &library)
{
    const qint64 owner=id ? *id : nextObjectId(doc);
    const auto layer=id ? doc.get(id,"").toObject() :
        Obj{{"id",owner},{"name","Camera"},{"origin","0 0 500"},{"camera","default"},
            {"zoom",1},{"fov",50},{"visible",true},{"solid",true}};
    require(layer.contains("camera"),"Choose a camera layer");
    const auto file=plainValue(layer.value("path")).toString();
    const auto queue=layer.value("queuemode").toString("random");
    const bool locked=id && doc.locked(*id);
    Obj draft{{"id",owner},{"create",!id},{"layer",layer},{"path",file},{"source","none"},
              {"locked",locked},{"queue",queue},{"editable",false},{"supported",false}};
    Obj data{{"paths",Arr{}}};
    try {
        if (!file.isEmpty()) {
            pkg::checkRelativePaths({file});
            require(file.endsWith(".json",Qt::CaseInsensitive),"Unsupported camera path reference");
            QByteArray bytes;
            bool packed=false;
            for (const auto &entry : doc.assets().entries()) if (entry.path==file) {
                packed=true;
                bytes=doc.assets().readEntry(file,MaxBytes);
                draft["source"]="package";
                break;
            }
            if (!packed) {
                require(!library.isEmpty(),"Specify the asset library to check this camera path");
                bytes=AssetCatalog(doc,library).supplement(file,MaxBytes);
                draft["source"]="engine";
            }
            data=json::object(bytes,file);
        }
        require(data.value("paths").isArray(),"Unknown camera path file");
        const auto paths=data.value("paths").toArray();
        draft["count"]=paths.size();
        require(paths.size()<=MaxPaths,"Too many camera paths");
        const auto general=doc.get({},"").toObject().value("general").toObject();
        require(general.value("orthogonalprojection").isObject() && layer.value("camera")=="default",
                "Only an orthographic default camera supports XY paths");
        require(!layer.contains("parent"),"Parented camera is read-only");
        require(!layer.value("path").isObject() && !layer.value("queuemode").isObject(),
                "Bound camera path or queue is read-only");
        require(!layer.contains("path") || layer.value("path").isString(),"Unknown camera reference type");
        require(!layer.contains("queuemode") || layer.value("queuemode").isString(),"Unknown camera queue type");
        require(queue=="random" || queue=="sequential","Unknown camera queue");
        for (const auto &v : paths) checkClip(v.toObject());
        draft["supported"]=true;
        draft["editable"]=!locked;
        if (locked) draft["reason"]="Layer is locked";
    } catch (const Error &e) {
        draft["reason"]=QString::fromUtf8(e.what());
    }
    draft["document"]=data;
    draft["expected"]=hash(QJsonDocument(draft).toJson(QJsonDocument::Compact));
    return draft;
}

QJsonObject apply(const QJsonObject &draft,const QJsonArray &steps)
{
    require(draft.value("editable").toBool(),draft.value("reason").toString("Camera path is read-only"));
    require(!steps.isEmpty() && steps.size()<=MaxEdits,"Invalid camera path batch length");
    auto result=draft;
    auto content=draft.value("document").toObject();
    auto paths=content.value("paths").toArray();
    auto mode=draft.value("queue").toString();
    const auto layer=draft.value("layer").toObject();
    // Bound the expansion of a batch even if a large, otherwise opaque clip is
    // duplicated hundreds of times. Ordinary key edits need no reserialization.
    qsizetype copied=0;
    for (const auto &entry : steps) {
        const auto step=entry.toObject();
        modify(paths,mode,layer,step);
        if (step.value("op")!="duplicate") continue;
        const int added=step.value("index").toInt()+1;
        copied+=compact(paths.at(added).toObject()).size();
        if (copied>=MaxBytes/2) {
            compact({{"paths",paths}});
            copied=0;
        }
    }
    content["paths"]=paths;
    compact(content);
    result["document"]=content;
    result["queue"]=mode;
    result["count"]=paths.size();
    return result;
}

QJsonObject sample(const QJsonObject &draft,int index,double frame)
{
    require(draft.value("supported").toBool(),draft.value("reason").toString("Unknown camera path"));
    const auto paths=draft.value("document").toObject().value("paths").toArray();
    require(index>=0 && index<paths.size(),"Invalid camera path index");
    const auto clip=paths.at(index).toObject();
    const auto options=clip.value("options").toObject();
    const int length=options.value("length").toInt();
    require(std::isfinite(frame) && frame>=0 && frame<=length,"Frame outside the selected path");
    Obj row{{"id",draft.value("id")},{"index",index},{"frame",frame},{"seconds",frame/options.value("fps").toDouble()},
            {"visible",clip.value("visible").toBool(true)},{"source","curve"}};
    for (const auto axis : {"x","y","zoom"}) row[axis]=timeline::evaluate(curve(clip,axis),frame);
    return row;
}

QJsonArray keys(const QJsonObject &clip)
{
    QMap<int,Obj> rows;
    for (const auto axis : {"x","y","zoom"}) {
        const auto channel=curve(clip,axis);
        for (const auto &v : channel) {
            const auto key=v.toObject();
            const auto f=key.value("frame").toInt();
            auto &row=rows[f];
            row["frame"]=f;
            row[axis]=key.value("value");
            const auto kind=timeline::interpolation(key);
            if (!row.contains("interpolation")) row["interpolation"]=kind;
            else if (row.value("interpolation")!=kind) row["interpolation"]="mixed";
        }
    }
    Arr result;
    for (const auto &row : std::as_const(rows)) result.append(row);
    return result;
}

QJsonObject edit(Document &doc,ObjectId id,const QString &library,const QJsonArray &steps,
                 const QString &expected,bool validateOnly)
{
    const auto before=open(doc,id,library);
    require(expected.isEmpty() || before.value("expected")==expected,"Camera path changed. Reopen the editor");
    const auto after=apply(before,steps);
    const auto owner=before.value("id").toInteger();
    require(id || after.value("count").toInt()>0,"A new camera requires a path");
    const bool dataChanged=before.value("document")!=after.value("document");
    const bool queueChanged=before.value("queue")!=after.value("queue");
    const bool changed=dataChanged || queueChanged;
    if (validateOnly || !changed) {
        auto result=after;
        result["changed"]=changed;
        result["validateOnly"]=validateOnly;
        return result;
    }
    QMap<QString,QByteArray> files;
    Obj fields;
    if (dataChanged) {
        const auto content=after.value("document").toObject();
        const auto bytes=compact(content);
        require(json::object(bytes,"camera path")==content,"Camera path did not round trip");
        fields["path"]=resource(doc,owner,bytes,files);
    }
    if (!id || queueChanged) fields["queuemode"]=after.value("queue");
    if (id) doc.design(owner,fields,files);
    else {
        auto layer=before.value("layer").toObject();
        for (auto it=fields.constBegin();it!=fields.constEnd();++it) layer[it.key()]=it.value();
        doc.appendLayer(layer,files);
    }
    auto result=open(doc,owner,library);
    result["changed"]=true;
    result["created"]=!id;
    return result;
}

} // namespace wpe::scene::camera
