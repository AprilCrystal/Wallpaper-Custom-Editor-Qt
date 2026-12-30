// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scripts.h"
#include "document.h"
#include <QSet>
#include <cmath>

namespace wpe::scene {
using pkg::Error;

namespace script {
namespace {
bool scalar(const QJsonValue &v)
{
    return v.isDouble() || v.isBool() || v.isString();
}

QString propertyType(const QString &path,const QJsonValue &v)
{
    if (v.isDouble()) return "number";
    if (v.isBool()) return "boolean";
    if (path!="/text" && v.isString()) {
        const auto pieces=v.toString().simplified().split(' ');
        if (pieces.size()>=2 && pieces.size()<=4) {
            for (const auto &s : pieces) {
                bool ok=false;
                const auto n=s.toDouble(&ok);
                if (!ok || !std::isfinite(n)) return "string";
            }
            return "Vec"+QString::number(pieces.size());
        }
    }
    return "string";
}

QJsonObject describeValue(const QJsonObject &layer,const QString &path,const QJsonValue &raw,bool implicit)
{
    const auto wrapper=raw.toObject();
    const auto fallback=raw.isObject() ? wrapper.value("value") : raw;
    if (!scalar(fallback)) return {};
    if (wrapper.contains("script") && !wrapper.value("script").isString()) return {};
    const auto source=wrapper.value("script").toString();
    const auto inputs=wrapper.value("scriptproperties").toObject();
    QJsonObject out{{"id",layer.value("id")},{"path",path},{"type",propertyType(path,fallback)},
                    {"implicit",implicit},{"attached",wrapper.contains("script")},
                    {"animation",wrapper.contains("animation")},{"inputCount",inputs.size()},
                    {"bound",wrapper.contains("user")},{"length",source.size()},
                    {"editable",source.size()<=MaxUnits && source.isValidUtf16()}};
    if (wrapper.contains("script")) {
        out.insert("lines",source.count('\n')+1);
        out.insert("sha256",fingerprint(source));
    }
    return out;
}
} // namespace

QJsonArray targets(const QJsonObject &layer,bool attachedOnly)
{
    QJsonArray attached,unused;
    QSet<QString> seen;
    auto add=[&](const QString &path,const QJsonValue &raw,bool implicit=false) {
        if (implicit && !path.startsWith("/effects/") && layer.contains(path.mid(1))) return;
        if (seen.contains(path) || (attachedOnly && !raw.toObject().contains("script"))) return;
        const auto descriptor=describeValue(layer,path,raw,implicit);
        if (descriptor.isEmpty()) return;
        if (attached.size()+unused.size()>=8192) throw Error("Too many script properties in layer");
        seen.insert(path);
        if (descriptor.value("attached").toBool()) attached.append(descriptor);
        else unused.append(descriptor);
    };
    for (const auto &name : {"origin","scale","angles","visible","alpha","color","text","brightness","volume",
                             "parallaxDepth","pointsize","maxwidth","zoom","fov","backgroundcolor","backgroundbrightness"}) {
        const auto v=layer.value(name);
        if (!v.isUndefined()) add("/"+QString(name),v);
    }
    if (!attachedOnly) {
        add("/visible",true,true);
        add("/scale","1 1 1",true);
        add("/angles","0 0 0",true);
        if (layer.contains("image") || layer.contains("text") || layer.contains("particle"))
            add("/alpha",1,true);
        if (layer.contains("image") || layer.contains("text"))
            add("/color","1 1 1",true);
    }
    // Explicit namespaces. Object identity, resource paths and script metadata
    // are not valid authoring targets.
    const auto group=[&](const QJsonObject &o,const QString &base) {
        for (auto it=o.constBegin();it!=o.constEnd();++it)
            add(base+json::escape(it.key()),it.value());
    };
    group(layer.value("instanceoverride").toObject(),"/instanceoverride/");
    const auto effects=layer.value("effects").toArray();
    for (int i=0;i<effects.size();++i) {
        if (!effects.at(i).isObject()) continue;
        const auto effect=effects.at(i).toObject();
        const auto path="/effects/"+QString::number(i);
        add(path+"/visible",effect.contains("visible") ? effect.value("visible") : QJsonValue(true),
            !effect.contains("visible"));
        const auto passes=effect.value("passes").toArray();
        for (int j=0;j<passes.size();++j)
            group(passes.at(j).toObject().value("constantshadervalues").toObject(),
                  path+"/passes/"+QString::number(j)+"/constantshadervalues/");
    }
    const auto tracks=layer.value("animationlayers").toArray();
    for (int i=0;i<tracks.size();++i) {
        const auto track=tracks.at(i).toObject();
        for (const auto key : {"visible","rate","weight"})
            if (track.contains(key)) add("/animationlayers/"+QString::number(i)+"/"+key,track.value(key));
    }
    for (const auto &v : std::as_const(unused)) attached.append(v);
    return attached;
}

QJsonObject describe(const QJsonObject &layer,const QString &path)
{
    for (const auto &r : targets(layer)) {
        auto item=r.toObject();
        if (item.value("path")!=path) continue;
        if (item.value("implicit").toBool()) {
            if (path=="/alpha") item.insert("fallback",1);
            else if (path=="/scale" || path=="/color") item.insert("fallback","1 1 1");
            else if (path=="/angles") item.insert("fallback","0 0 0");
            else item.insert("fallback",true);
        } else {
            const auto field=json::at(layer,json::splitPointer(path));
            const auto wrapper=field.toObject();
            item.insert("fallback",field.isObject() ? wrapper.value("value") : field);
            for (const auto &key : {"script","scriptproperties","user"})
                if (wrapper.contains(key)) item.insert(key,wrapper.value(key));
        }
        return item;
    }
    throw Error("Unsupported SceneScript property");
}

QJsonObject list(const QJsonObject &scene,std::optional<qint64> id)
{
    QJsonArray rows;
    bool found=false;
    for (const auto &item : scene.value("objects").toArray()) {
        const auto layer=item.toObject();
        if (id && layer.value("id").toInteger()!=*id) continue;
        found=true;
        const auto attached=targets(layer,true);
        for (const auto &s : attached) {
            if (rows.size()>=32768) throw Error("Too many scripts, specify a layer ID");
            auto row=s.toObject();
            row.insert("layer",layer.value("name").toString().left(256));
            rows.append(row);
        }
    }
    if (id && !found) throw Error("Unknown layer");
    return {{"scripts",rows},{"count",rows.size()}};
}

QJsonObject applyInputs(QJsonObject original,const QJsonObject &changes)
{
    if (changes.size()>256) throw Error("Too many script inputs");
    for (auto i=changes.constBegin();i!=changes.constEnd();++i) {
        const auto prop=original.value(i.key());
        auto wrapper=prop.toObject();
        const auto old=prop.isObject() ? wrapper.value("value") : prop;
        const auto value=i.value();
        if (!scalar(value) || value.type()!=old.type() ||
            (value.isString() && (value.toString().contains(QChar::Null) || value.toString().size()>16384)) ||
            (propertyType({},old).startsWith("Vec") && propertyType({},old)!=propertyType({},value)))
            throw Error("Unknown or incompatible script input: "+i.key());
        if (prop.isObject()) {
            wrapper.insert("value",value);
            original.insert(i.key(),wrapper);
        } else original.insert(i.key(),value);
    }
    return original;
}
} // namespace script

void Document::editScript(qint64 id,const QString &pointer,const QJsonValue &source,
                          const QJsonObject &inputs,const QString &expectedHash)
{
    if (locked(id)) throw Error("Layer is locked");
    const auto object=layer(order(id));
    const auto info=script::describe(object,pointer);
    const auto previous=info.value("script");
    const auto path=resolve(id,pointer);
    if (!expectedHash.isEmpty() && script::fingerprint(previous.toString())!=expectedHash)
        throw Error("The script has changed. Reopen it before saving");
    if (!source.isUndefined() && !source.isString() && !source.isNull()) throw Error("Expected script text or null");
    if (source.isNull() && !inputs.isEmpty()) throw Error("Cannot change inputs when detaching a script");
    if (!source.isString() && !previous.isString() && !inputs.isEmpty()) throw Error("No attached script");
    if (source.isString() && source!=previous) {
        if (source.toString().trimmed().isEmpty()) throw Error("Use null to detach a script");
        const auto report=script::check(source.toString());
        if (!report.value("ok").toBool()) {
            const auto first=report.value("diagnostics").toArray().first().toObject();
            throw Error(QString("Script %1:%2 %3").arg(first.value("line").toInt())
                        .arg(first.value("column").toInt()).arg(first.value("message").toString()));
        }
    }
    const bool implicit=info.value("implicit").toBool();
    const auto raw=implicit ? info.value("fallback") : json::at(m_scene,path);
    QJsonObject next=raw.isObject() ? raw.toObject() : QJsonObject{{"value",raw}};
    QList<json::Patch> edits;
    if (source.isNull()) {
        if (!previous.isString()) return;
        next.remove("script");
        if (next.size()==1) { change(path,next.value("value"),"Detach SceneScript"); return; }
        edits.append(json::removeMember(m_raw,path,"script"));
    } else if (source.isString() && source!=previous) {
        next.insert("script",source);
        if (implicit) {
            auto parent=path;
            const auto key=parent.takeLast();
            edits.append(json::insertMembers(m_raw,parent,{{key,next}}));
        } else if (!raw.isObject()) edits.append(json::replacement(m_raw,path,next));
        else if (previous.isString()) edits.append(json::replacement(m_raw,path+QStringList{"script"},source));
        else edits.append(json::insertMembers(m_raw,path,{{"script",source}}));
    }
    if (!inputs.isEmpty()) {
        const auto old=next.value("scriptproperties").toObject();
        const auto updated=script::applyInputs(old,inputs);
        for (auto i=inputs.constBegin();i!=inputs.constEnd();++i) {
            if (old.value(i.key())==updated.value(i.key())) continue;
            auto dest=path+QStringList{"scriptproperties",i.key()};
            if (old.value(i.key()).isObject()) dest.append("value");
            edits.append(json::replacement(m_raw,dest,i.value()));
        }
        next.insert("scriptproperties",updated);
    }
    if (!edits.isEmpty()) commit(path,next,edits,"Edit SceneScript");
}
} // namespace wpe::scene
