// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "timeline.h"
#include "document.h"
#include "scripts.h"
#include <QSet>
#include <algorithm>
#include <cmath>

namespace wpe::scene::timeline {
using pkg::Error;
namespace {
using Object=QJsonObject;
using Array=QJsonArray;

void ensure(bool ok,const QString &message)
{
    if (!ok) throw Error(message);
}

void fields(const Object &o,const QStringList &allowed)
{
    for (auto i=o.constBegin();i!=o.constEnd();++i)
        if (!allowed.contains(i.key())) throw Error("Unknown timeline field: "+i.key());
}

int integer(const QJsonValue &v,int lo,int hi,const QString &field)
{
    const auto n=v.toInt(lo-1);
    ensure(n>=lo && n<=hi,"Invalid "+field+" ("+QString::number(lo)+".."+QString::number(hi)+")");
    return n;
}

double number(const QJsonValue &v,const QString &field)
{
    ensure(v.isDouble() && std::isfinite(v.toDouble()) && std::abs(v.toDouble())<=MaxValue,"Invalid "+field);
    return v.toDouble();
}

void flags(const Object &o,const QStringList &names)
{
    for (const auto &name : names)
        ensure(!o.contains(name) || o.value(name).isBool(),"Expected boolean "+name);
}

void validateHandle(const Object &h,bool front)
{
    flags(h,{"enabled","magic"});
    if (!h.value("enabled").toBool()) return;
    double x=number(h.value("x"),"handle x")*(front ? 1 : -1);
    ensure(x>=0 && x<=1,"Handle crosses the channel or its key");
    number(h.value("y"),"handle y");
}

void validate(const Object &a,int count)
{
    const auto options=option(a);
    const int end=integer(options.value("length"),1,MaxLength,"duration in frames");
    integer(options.value("fps"),1,MaxFps,"frames per second");
    const auto mode=options.value("mode").toString();
    ensure(mode=="loop" || mode=="single" || mode=="mirror","Unsupported timeline playback mode");
    flags(options,{"startpaused"});
    if (options.contains("wraploop") && !options.value("wraploop").isNull()) flags(options,{"wraploop"});
    flags(a,{"relative"});
    if (options.contains("name")) ensure(options.value("name").isString(),"Unknown animation name format");
    if (options.contains("children")) ensure(options.value("children").isArray(),"Unknown child track format");
    if (options.contains("parent")) ensure(options.value("parent").isObject(),"Unknown parent track format");
    for (auto i=a.constBegin();i!=a.constEnd();++i) {
        const auto k=i.key();
        if (k.startsWith('c') && k.size()>1 && k[1].isDigit()) {
            bool ok=false;
            const int part=k.mid(1).toInt(&ok);
            ensure(ok && part>=0 && part<count && channel(part)==k,"Unsupported animation channel");
        }
    }
    for (int axis=0;axis<count;++axis) {
        const auto keys=a.value(channel(axis)).toArray();
        ensure(!keys.isEmpty() && keys.size()<=MaxKeys,"Missing channel or too many keyframes");
        int prior=-1;
        for (const auto &item : keys) {
            const auto key=item.toObject();
            const int f=integer(key.value("frame"),0,end,"keyframe position");
            ensure(f>prior,"Duplicate or unsorted keyframe");
            prior=f;
            number(key.value("value"),"keyframe value");
            flags(key,{"step","lockangle","locklength"});
            for (const auto &side : {"front","back"}) {
                const auto h=key.value(side);
                ensure(h.isUndefined() || h.isObject(),"Unknown tangent format");
                validateHandle(h.toObject(),side==QString("front"));
            }
        }
    }
}

QJsonValue original(const Object &layer,const QString &path,bool implicit)
{
    if (implicit) return QJsonValue::Undefined;
    return json::at(layer,json::splitPointer(path)).toObject().value("animation");
}

bool candidate(const Object &row)
{
    const auto type=row.value("type").toString();
    return row.value("animation").toBool() || type=="number" || type.startsWith("Vec");
}

Object makeKey(Object key,const Object &step,int frame)
{
    const bool adding=key.isEmpty();
    key.insert("frame",frame);
    if (adding || step.contains("value")) key.insert("value",number(step.value("value"),"keyframe value"));
    flags(step,{"lockangle","locklength"});
    for (const auto name : {"lockangle","locklength"}) {
        if (step.contains(name)) key.insert(name,step.value(name));
        else if (adding) key.insert(name,true);
    }
    const auto custom=step.contains("back") || step.contains("front");
    if (adding || step.contains("interpolation") || custom) {
        const auto kind=step.contains("interpolation") ? step.value("interpolation").toString()
                                                     : QString(custom ? "custom" : "linear");
        ensure(kind=="step" || kind=="smooth" || kind=="linear" || kind=="custom","Unsupported interpolation");
        ensure((kind=="custom")==custom,"Custom interpolation requires at least one handle and vice versa");
        if (kind=="step") key.insert("step",true);
        else key.remove("step");
        // Keep opaque editor metadata on both handles, including the one not dragged.
        for (const auto side : {"back","front"}) {
            auto edge=key.value(side).toObject();
            const int sign=side==QString("front") ? 1 : -1;
            if (custom && !step.contains(side) && !adding) continue;
            if (!edge.contains("x") || kind=="smooth") edge.insert("x",sign);
            if (!edge.contains("y") || kind=="smooth") edge.insert("y",0);
            if (kind=="smooth") edge.insert("magic",true);
            else edge.remove("magic");
            edge.insert("enabled",kind=="smooth");
            if (step.contains(side)) {
                const auto input=step.value(side).toObject();
                fields(input,{"x","y","enabled"});
                flags(input,{"enabled"});
                ensure(input.contains("x") && input.contains("y"),"Supply both handle coordinates");
                edge.insert("x",number(input.value("x"),"handle x"));
                edge.insert("y",number(input.value("y"),"handle y"));
                edge.insert("enabled",input.value("enabled").toBool(true));
                validateHandle(edge,sign>0);
            }
            key.insert(side,edge);
        }
    }
    return key;
}

using KeyMap=QMap<int,Object>;
KeyMap byFrame(const Array &keys)
{
    KeyMap map;
    for (const auto &k : keys) map.insert(k.toObject().value("frame").toInt(),k.toObject());
    return map;
}

Array ordered(const KeyMap &map)
{
    Array out;
    for (const auto &key : map) out.append(key);
    return out;
}

void transfer(Object &a,int count,const Object &s,const QString &op)
{
    const auto refs=s.value("keys").toArray();
    ensure(!refs.isEmpty() && refs.size()<=MaxKeys,"Choose at least one keyframe");
    const bool remove=op=="delete";
    const auto offset=remove ? 0 : integer(s.value("offset"),-MaxLength,MaxLength,"frame offset");
    if (!remove) ensure(offset!=0,"Frame offset must be non-zero");
    int end=option(a).value("length").toInt();
    const bool wrap=option(a).value("wraploop").toBool();
    QMap<int,QSet<int>> selected;
    for (const auto &ref : refs) {
        auto entry=ref.toObject();
        fields(entry,{"channel","frame"});
        const int axis=integer(entry.value("channel"),0,count-1,"channel");
        const int f=integer(entry.value("frame"),0,end,"selected frame");
        ensure(!selected[axis].contains(f),"Duplicate keyframe selection");
        selected[axis].insert(f);
    }
    for (auto i=selected.constBegin();i!=selected.constEnd();++i) {
        const auto c=channel(i.key());
        auto keys=byFrame(a.value(c).toArray());
        auto next=keys;
        for (int f : i.value()) {
            ensure(keys.contains(f),"Keyframe not found");
            if (op!="copy") next.remove(f);
        }
        if (!remove) for (int f : i.value()) {
            const auto dest=f+offset;
            ensure(dest>=0 && dest<=end-int(wrap),"Destination outside the editable timeline");
            ensure(!next.contains(dest),"A keyframe already occupies the destination");
            auto key=keys.value(f);
            key.insert("frame",dest);
            next.insert(dest,key);
        }
        ensure(!next.isEmpty(),"Each channel needs one keyframe. Remove the track to delete all keys");
        a.insert(c,ordered(next));
    }
}

void settings(Object &a,int count,const Object &s,bool create)
{
    auto o=option(a);
    const int prior=o.value("length").toInt();
    flags(s,{"startpaused","wraploop","scaleKeys"});
    if (s.contains("name")) {
        const auto name=s.value("name").toString();
        ensure(s.value("name").isString() && name.size()<=256 && name.isValidUtf16() &&
               !name.contains(QChar::Null) && !name.contains('\n') && !name.contains('\r'),"Invalid animation name");
        if (name.isEmpty()) o.remove("name");
        else o.insert("name",name);
    }
    for (const auto name : {"fps","length","mode","startpaused","wraploop"})
        if (s.contains(name)) o.insert(name,s.value(name));
    const int end=integer(o.value("length"),1,MaxLength,"duration in frames");
    const bool closing=o.value("wraploop").toBool();
    if (closing) ensure(o.value("mode")=="loop","Smooth wrapping requires loop mode");
    if (!create && end!=prior && o.contains("events"))
        ensure(o.value("events").isArray() && o.value("events").toArray().isEmpty(),
               "Animation has events. Retime events explicitly before changing duration");
    if (!create && (end!=prior || (closing && !option(a).value("wraploop").toBool()))) {
        for (int axis=0;axis<count;++axis) {
            const auto c=channel(axis);
            auto keys=a.value(c).toArray();
            int last=-1;
            for (int i=0;i<keys.size();++i) {
                auto key=keys.at(i).toObject();
                const int previous=key.value("frame").toInt();
                const int f=s.value("scaleKeys").toBool() ? qRound(double(previous)*end/prior) : previous;
                ensure(f<=end-int(closing),"Move end keys before shortening the animation or enabling smooth wrapping");
                ensure(f>last,"Retiming would merge keyframes");
                if (f!=previous) {
                    key.insert("frame",f);
                    keys.replace(i,key);
                }
                last=f;
            }
            a.insert(c,keys);
        }
    }
    a.insert("options",o);
}

QString simple(const QString &path)
{
    const auto parts=json::splitPointer(path);
    ensure(parts.size()==1 && !parts.first().isEmpty(),"Combined tracks require a direct layer property");
    return parts.first();
}

Slot related(const Slot &s,const QJsonValue &ref)
{
    const auto object=ref.toObject();
    const auto key=object.value("key").toString();
    ensure(!key.isEmpty() && object.size()==1,"Unknown or cross-layer animation link");
    return {s.first,"/"+json::escape(key)};
}
} // namespace

QJsonObject upsertKey(const QJsonObject &old,const QJsonObject &changes,int frame)
{
    return makeKey(old,changes,frame);
}

void validateCurve(const QJsonObject &animation,int count)
{
    validate(animation,count);
}

Draft::Draft(const Object &scene)
{
    for (const auto &raw : scene.value("objects").toArray()) {
        const auto layer=raw.toObject();
        m_layers.insert(layer.value("id").toInteger(),layer);
    }
}

Object Draft::layer(qint64 id) const
{
    const auto found=m_layers.constFind(id);
    if (found==m_layers.cend()) throw Error("Unknown timeline layer");
    return *found;
}

Object Draft::animation(const Slot &slot) const
{
    const auto it=m_edits.constFind(slot);
    if (it!=m_edits.cend()) return *it;
    const auto object=layer(slot.first);
    const auto info=script::describe(object,slot.second);
    return original(object,slot.second,info.value("implicit").toBool()).toObject();
}

Object Draft::describe(const Slot &slot) const
{
    const auto object=layer(slot.first);
    const auto info=script::describe(object,slot.second);
    ensure(candidate(info),"Choose a numeric or vector property");
    const auto base=components(info.value("fallback"));
    const bool implicit=info.value("implicit").toBool();
    const auto raw=original(object,slot.second,implicit);
    const auto a=m_edits.value(slot,raw.toObject());
    Object out{{"id",slot.first},{"path",slot.second},{"base",base},{"type",info.value("type")},
               {"implicit",implicit},{"bound",info.value("bound")},{"script",info.value("attached")},
               {"channels",base.size()},{"animated",!a.isEmpty()},{"editable",true},{"animation",a}};
    try {
        ensure(!base.isEmpty(),"Unknown animation base value");
        if (!m_edits.contains(slot) && !raw.isUndefined()) ensure(raw.isObject() && !a.isEmpty(),"Unknown animation format");
        if (!a.isEmpty()) validate(a,base.size());
    } catch (const Error &e) {
        out.insert("editable",false);
        out.insert("reason",QString::fromUtf8(e.what()));
    }
    return out;
}

Array Draft::targets(qint64 id,bool animatedOnly) const
{
    const auto object=layer(id);
    Array rows;
    for (const auto &item : script::targets(object)) {
        const auto ref=item.toObject();
        if (!candidate(ref)) continue;
        const auto path=ref.value("path").toString();
        const Slot slot{id,path};
        if (animatedOnly && !ref.value("animation").toBool() && !m_edits.contains(slot)) continue;
        const auto raw=original(object,path,ref.value("implicit").toBool());
        const auto a=m_edits.value(slot,raw.toObject());
        const bool present=m_edits.contains(slot) ? !a.isEmpty() : !raw.isUndefined();
        if (!present && animatedOnly) continue;
        Object entry{{"id",id},{"layer",object.value("name").toString().left(256)},{"path",path},
                     {"type",ref.value("type")},{"animated",present},{"implicit",ref.value("implicit")},
                     {"script",ref.value("attached")},{"bound",ref.value("bound")}};
        if (present) {
            int axes=0,total=0;
            for (int axis=0;axis<4;++axis) {
                const auto keys=a.value(channel(axis)).toArray();
                if (keys.isEmpty()) continue;
                ++axes;
                total+=keys.size();
            }
            entry.insert("channels",axes);
            entry.insert("keys",total);
            entry.insert("options",option(a));
            entry.insert("relative",a.value("relative").toBool());
        }
        rows.append(entry);
    }
    return rows;
}

Object Draft::list(std::optional<qint64> id) const
{
    Array rows;
    int channels=0,count=0;
    if (id) layer(*id);
    for (auto it=m_layers.constBegin();it!=m_layers.constEnd();++it) {
        if (id && it.key()!=*id) continue;
        for (const auto &v : targets(it.key(),true)) {
            ensure(rows.size()<32768,"Too many animation tracks, specify a layer");
            channels+=v.toObject().value("channels").toInt();
            count+=v.toObject().value("keys").toInt();
            rows.append(v);
        }
    }
    return {{"tracks",rows},{"count",rows.size()},{"channels",channels},{"keys",count}};
}

void Draft::put(const Slot &slot,const Object &a)
{
    const auto object=layer(slot.first);
    const auto info=script::describe(object,slot.second);
    if (!a.isEmpty()) validate(a,components(info.value("fallback")).size());
    const auto previous=original(object,slot.second,info.value("implicit").toBool());
    if (a==previous.toObject()) m_edits.remove(slot);
    else m_edits.insert(slot,a);
}

QList<Slot> Draft::group(const Slot &slot) const
{
    const auto own=option(animation(slot));
    const auto root=own.contains("parent") ? related(slot,own.value("parent")) : slot;
    const auto main=option(animation(root));
    ensure(!main.isEmpty() && !main.contains("parent"),"Broken animation group");
    QList<Slot> joined{root};
    for (const auto &ref : main.value("children").toArray()) {
        const Slot child=related(root,ref);
        const auto sub=option(animation(child));
        ensure(!joined.contains(child) && !sub.contains("children") &&
               related(child,sub.value("parent"))==root,"Inconsistent animation group");
        joined.append(child);
    }
    ensure(joined.contains(slot),"Missing reverse animation link");
    return joined;
}

void Draft::apply(const Array &steps)
{
    ensure(!steps.isEmpty() && steps.size()<=MaxSteps,"Expected 1 to 4096 timeline commands");
    auto next=*this;
    for (const auto &s : steps) next.step(s.toObject());
    m_edits.swap(next.m_edits);
}

void Draft::step(const Object &s)
{
    const auto op=s.value("op").toString();
    const Slot slot{s.value("id").toInteger(-1),s.value("path").toString()};
    ensure(slot.first>=0 && !slot.second.isEmpty(),"Expected a layer id and a property path");
    const auto info=describe(slot);
    ensure(info.value("editable").toBool(),info.value("reason").toString());
    auto a=info.value("animation").toObject();
    const auto base=info.value("base").toArray();
    const int count=base.size();
    const QStringList common{"id","path","op"};
    ensure(op=="create" ? a.isEmpty() : !a.isEmpty(),op=="create" ? "Track already exists" : "Track not found");
    if (op=="create" || op=="options") {
        auto allowed=common+QStringList{"fps","length","mode","wraploop","startpaused","name","relative"};
        const bool create=op=="create";
        if (!create) allowed.append("scaleKeys");
        fields(s,allowed);
        flags(s,{"relative"});
        if (create) {
            a.insert("options",Object{{"fps",30},{"length",60},{"mode","loop"},{"wraploop",QJsonValue::Null}});
            for (int i=0;i<count;++i) {
                const double start=s.value("relative").toBool() ? 0. : base.at(i).toDouble();
                a.insert(channel(i),Array{makeKey({},{{"value",start}},0)});
            }
            if (s.value("relative").toBool()) a.insert("relative",true);
            settings(a,count,s,true);
            put(slot,a);
            return;
        }
        if (s.contains("relative") && s.value("relative")!=a.value("relative").toBool()) {
            const bool relative=s.value("relative").toBool();
            for (int i=0;i<count;++i) {
                auto keys=a.value(channel(i)).toArray();
                const double delta=base.at(i).toDouble()*(relative ? -1 : 1);
                for (int j=0;j<keys.size();++j) {
                    auto key=keys.at(j).toObject();
                    key.insert("value",key.value("value").toDouble()+delta);
                    keys.replace(j,key);
                }
                a.insert(channel(i),keys);
            }
            a.insert("relative",relative);
        }
        auto timing=s;
        for (const auto &name : common) timing.remove(name);
        timing.remove("relative");
        if (!timing.isEmpty()) {
            const auto members=group(slot);
            for (const auto &other : members) {
                if (other==slot) continue;
                auto options=timing;
                options.remove("name");
                if (options.isEmpty()) continue;
                const auto desc=describe(other);
                ensure(desc.value("editable").toBool(),"Unsupported linked track");
                auto track=desc.value("animation").toObject();
                settings(track,desc.value("channels").toInt(),options,false);
                put(other,track);
            }
            settings(a,count,s,false);
        }
    } else if (op=="key") {
        fields(s,common+QStringList{"frame","channel","value","back","front","interpolation","lockangle","locklength"});
        const auto c=channel(integer(s.value("channel"),0,count-1,"channel"));
        const auto o=option(a);
        const int frame=integer(s.value("frame"),0,o.value("length").toInt()-int(o.value("wraploop").toBool()),"frame");
        auto keys=byFrame(a.value(c).toArray());
        keys.insert(frame,makeKey(keys.value(frame),s,frame));
        a.insert(c,ordered(keys));
    } else if (op=="paste") {
        fields(s,common+QStringList{"keys"});
        // A copied key can be moved, edited or deleted before a later paste.
        // Preserve its exact handles and unrecognised fields, then validate
        // the whole resulting animation just like any other edit in put().
        const auto entries=s.value("keys").toArray();
        ensure(!entries.isEmpty() && entries.size()<=MaxKeys,"Invalid keyframe clipboard size");
        const auto o=option(a);
        const int end=o.value("length").toInt()-int(o.value("wraploop").toBool());
        QMap<int,KeyMap> channels;
        for (const auto &entry : entries) {
            const auto ref=entry.toObject();
            fields(ref,{"channel","frame","snapshot"});
            const int axis=integer(ref.value("channel"),0,count-1,"channel");
            const int dest=integer(ref.value("frame"),0,end,"paste position");
            auto snapshot=ref.value("snapshot").toObject();
            integer(snapshot.value("frame"),0,MaxLength,"copied frame");
            ensure(!snapshot.value("virtual").toBool(),"Cannot paste a virtual end key");
            if (!channels.contains(axis)) channels.insert(axis,byFrame(a.value(channel(axis)).toArray()));
            auto &destinations=channels[axis];
            ensure(!destinations.contains(dest),"A keyframe already occupies the destination");
            snapshot.insert("frame",dest);
            destinations.insert(dest,snapshot);
        }
        for (auto i=channels.cbegin();i!=channels.cend();++i) a.insert(channel(i.key()),ordered(i.value()));
    } else if (op=="move" || op=="copy" || op=="delete") {
        auto allowed=common+QStringList{"keys"};
        if (op!="delete") allowed.append("offset");
        fields(s,allowed);
        transfer(a,count,s,op);
    } else if (op=="link") {
        fields(s,common+QStringList{"parent"});
        const Slot parent{slot.first,s.value("parent").toString()};
        ensure(parent!=slot && group(slot).size()==1 && group(parent).first()==parent,"Choose a separate root track");
        const auto desc=describe(parent);
        ensure(desc.value("editable").toBool() && desc.value("animated").toBool(),"Unknown parent track");
        auto main=desc.value("animation").toObject();
        auto master=option(main),o=option(a);
        for (const auto &name : {"length","fps","mode"})
            ensure(master.value(name)==o.value(name),"Match length, frame rate and mode before linking");
        for (const auto &name : {"wraploop","startpaused"})
            ensure(master.value(name).toBool()==o.value(name).toBool(),"Match loop and pause settings before linking");
        auto children=master.value("children").toArray();
        children.append(Object{{"key",simple(slot.second)}});
        master.insert("children",children);
        main.insert("options",master);
        o.insert("parent",Object{{"key",simple(parent.second)}});
        a.insert("options",o);
        put(parent,main);
    } else if (op=="unlink") {
        fields(s,common);
        const auto parent=group(slot).first();
        ensure(parent!=slot,"Choose a child animation to unlink");
        auto main=animation(parent);
        auto master=option(main),o=option(a);
        auto children=master.value("children").toArray();
        for (int i=0;i<children.size();++i)
            if (related(parent,children.at(i))==slot) { children.removeAt(i); break; }
        if (children.isEmpty()) master.remove("children");
        else master.insert("children",children);
        main.insert("options",master);
        o.remove("parent");
        a.insert("options",o);
        put(parent,main);
    } else if (op=="remove") {
        fields(s,common);
        ensure(group(slot).size()==1,"Unlink this animation before removing it");
        a={};
    } else throw Error("Unknown timeline operation: "+op);
    put(slot,a);
}
} // namespace wpe::scene::timeline

namespace wpe::scene {
namespace {
QJsonValue withProperty(QJsonValue root,const QStringList &tokens,int index,const QJsonValue &next)
{
    if (index==tokens.size()) return next;
    const auto &key=tokens.at(index);
    if (root.isArray()) {
        auto items=root.toArray();
        bool valid=false;
        const int row=key.toInt(&valid);
        if (!valid || row<0 || row>=items.size()) throw pkg::Error("Invalid timeline array path");
        items.replace(row,withProperty(items.at(row),tokens,index+1,next));
        return items;
    }
    if (!root.isObject()) throw pkg::Error("Invalid timeline property path");
    auto fields=root.toObject();
    fields.insert(key,withProperty(fields.value(key),tokens,index+1,next));
    return fields;
}
} // namespace

QList<json::Patch> Document::timelinePatches(const QJsonArray &steps,QJsonArray &objects) const
{
    objects=m_scene.value("objects").toArray();
    if (steps.isEmpty()) return {};
    timeline::Draft draft(m_scene);
    for (const auto &s : steps)
        if (locked(s.toObject().value("id").toInteger(-1))) throw pkg::Error("Layer is locked");
    draft.apply(steps);
    if (draft.changes().isEmpty()) return {};
    QList<json::Patch> patches;
    QMap<int,QJsonObject> additions;
    for (auto i=draft.changes().constBegin();i!=draft.changes().constEnd();++i) {
        const auto &[id,pointer]=i.key();
        const int row=order(id);
        const auto original=layer(row);
        const auto info=script::describe(original,pointer);
        const bool implicit=info.value("implicit").toBool();
        const auto path=resolve(id,pointer);
        const auto raw=implicit ? info.value("fallback") : json::at(m_scene,path);
        auto wrapped=raw.isObject() ? raw.toObject() : QJsonObject{{"value",raw}};
        QJsonValue next;
        if (i.value().isEmpty()) {
            wrapped.remove("animation");
            if (wrapped.size()==1 && wrapped.contains("value")) {
                next=wrapped.value("value");
                patches.append(json::replacement(m_raw,path,next));
            } else {
                next=wrapped;
                patches.append(json::removeMember(m_raw,path,"animation"));
            }
        } else {
            wrapped.insert("animation",i.value());
            next=wrapped;
            if (implicit) {
                if (path.size()!=3) throw pkg::Error("Unsupported implicit animation property");
                additions[row].insert(path.last(),wrapped);
            } else if (!raw.isObject()) patches.append(json::replacement(m_raw,path,wrapped));
            else if (raw.toObject().contains("animation"))
                patches.append(json::replacement(m_raw,path+QStringList{"animation"},i.value()));
            else patches.append(json::insertMembers(m_raw,path,{{"animation",i.value()}}));
        }
        objects.replace(row,withProperty(objects.at(row),json::splitPointer(pointer),0,next));
    }
    for (auto i=additions.constBegin();i!=additions.constEnd();++i)
        patches.append(json::insertMembers(m_raw,{"objects",QString::number(i.key())},i.value()));
    return patches;
}

bool Document::editTimeline(const QJsonArray &steps)
{
    if (steps.isEmpty()) throw pkg::Error("Expected timeline commands");
    QJsonArray objects;
    auto patches=timelinePatches(steps,objects);
    if (patches.isEmpty()) return false;
    commit({"objects"},objects,patches,"Edit animation tracks");
    return true;
}
} // namespace wpe::scene
