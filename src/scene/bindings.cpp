// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "properties.h"
#include "document.h"
#include <cmath>

namespace wpe::scene {
namespace {
using pkg::Error;
bool rgbShape(const QString &s)
{
    const auto parts=s.simplified().split(' ');
    if (parts.size()!=3) return false;
    for (const auto &p : parts) {
        bool ok=false;
        const auto n=p.toDouble(&ok);
        if (!ok || !std::isfinite(n)) return false;
    }
    return true;
}

QJsonObject descriptor(const QJsonValue &raw,const QString &path,QString type={},bool implicit=false)
{
    const auto wrapper=raw.toObject();
    const auto saved=raw.isObject() ? wrapper.value("value") : raw;
    if (type.isEmpty()) {
        if (saved.isBool()) type="bool";
        else if (saved.isDouble()) type="slider";
        else if (saved.isString() && rgbShape(saved.toString())) type="color";
        else return {};
    }
    if ((type=="bool" && !saved.isBool()) ||
        (type=="slider" && !saved.isDouble() && !(path=="/scale" && rgbShape(saved.toString()))) ||
        ((type=="color" || type=="textinput") && !saved.isString())) return {};
    return {{"path",path},{"type",type},{"fallback",saved},{"implicit",implicit},
            {"user",wrapper.value("user")},{"script",wrapper.contains("script")},{"animation",wrapper.contains("animation")}};
}

void inputs(const QJsonValue &o,const QString &base,QJsonArray &out)
{
    const auto props=o.toObject().value("scriptproperties").toObject();
    for (auto i=props.begin();i!=props.end();++i) {
        auto item=descriptor(i.value(),base+"/scriptproperties/"+json::escape(i.key()));
        if (!item.isEmpty()) out.append(item);
    }
}
} // namespace

QJsonArray propertyTargets(const QJsonObject &o)
{
    QJsonArray out;
    const auto append=[&](const QString &path,const QJsonValue &raw,QString type={},bool implicit=false) {
        auto item=descriptor(raw,path,type,implicit);
        if (!item.isEmpty()) out.append(item);
        inputs(raw,path,out);
    };
    append("/visible",o.contains("visible") ? o.value("visible") : QJsonValue(true),"bool",!o.contains("visible"));
    for (auto key : {"alpha","color","brightness","scale","volume","pointsize","text","zoom","fov","backgroundcolor",
                     "backgroundbrightness","origin","angles","parallaxDepth"}) {
        const QString name=key;
        const auto v=o.value(name);
        const bool drawable=o.contains("text") || o.contains("image") || o.contains("particle");
        if (name=="origin" || name=="angles" || name=="parallaxDepth") {
            inputs(v,"/"+name,out);
            continue;
        }
        if (drawable && name=="alpha" && v.isUndefined()) append("/alpha",1,"slider",true);
        else if ((o.contains("text") || o.contains("image")) && name=="color" && v.isUndefined())
            append("/color","1 1 1","color",true);
        else if (!v.isUndefined()) append("/"+name,v,name=="text" ? "textinput" :
                                          name.contains("color") ? "color" : "slider");
    }
    const auto particles=o.value("instanceoverride").toObject();
    for (auto i=particles.begin();i!=particles.end();++i)
        append("/instanceoverride/"+json::escape(i.key()),i.value());
    const auto effects=o.value("effects").toArray();
    for (int i=0;i<effects.size();++i) {
        if (!effects.at(i).isObject()) continue;
        const auto effect=effects.at(i).toObject();
        const auto path="/effects/"+QString::number(i);
        append(path+"/visible",effect.contains("visible") ? effect.value("visible") : QJsonValue(true),
               "bool",!effect.contains("visible"));
        const auto passes=effect.value("passes").toArray();
        for (int j=0;j<passes.size();++j) {
            const auto base=path+"/passes/"+QString::number(j)+"/constantshadervalues/";
            const auto values=passes.at(j).toObject().value("constantshadervalues").toObject();
            for (auto k=values.begin();k!=values.end();++k)
                append(base+json::escape(k.key()),k.value());
        }
    }
    return out;
}

void Document::bindProperty(qint64 id,const QString &pointer,const QJsonValue &user)
{
    if (locked(id)) throw Error("Layer is locked");
    const int index=order(id);
    QJsonObject target;
    for (const auto &v : propertyTargets(layer(index)))
        if (v.toObject().value("path")==pointer) {target=v.toObject();break;}
    if (target.isEmpty()) throw Error("Unsupported binding target");
    const auto path=resolve(id,pointer);
    const bool implicit=target.value("implicit").toBool();
    const auto saved=implicit ? target.value("fallback") : json::at(m_scene,path);
    auto next=saved.toObject();
    if (!saved.isObject()) next.insert("value",saved);
    const auto old=next.value("user").toObject();
    for (auto i=old.constBegin();i!=old.constEnd();++i)
        if (i.key()!="name" && i.key()!="condition") throw Error("Unknown binding metadata, preserved unchanged");
    if (user.isNull()) {
        if (!next.contains("user")) return;
        next.remove("user");
    } else {
        const auto key=user.isString() ? user.toString() : user.toObject().value("name").toString();
        const auto control=controls().value(key).toObject();
        if (!editableControl(control)) throw Error("Unknown or unsupported user property: "+key);
        const auto type=control.value("type").toString();
        if (type=="combo" && target.value("type")=="bool") {
            const auto option=user.toObject().value("condition");
            bool found=false;
            for (const auto &v : control.value("options").toArray())
                if (v.toObject().value("value").toVariant().toString()==option.toString()) found=true;
            if (!option.isString() || !found || user.toObject().size()!=2) throw Error("Choose an existing combo option");
        } else if (!user.isString() || type!=target.value("type").toString())
            throw Error("Property and target types do not match");
        next.insert("user",user);
    }
    const auto value=next.size()==1 ? next.value("value") : QJsonValue(next);
    if (saved==value) return;
    auto parent=path;
    const auto last=parent.takeLast();
    const auto patch=implicit ? json::insertMembers(m_raw,parent,{{last,value}}) : json::replacement(m_raw,path,value);
    commit(path,value,{patch},"Bind "+pointer);
}
} // namespace wpe::scene
