// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "audio.h"
#include "assets.h"
#include "components.h"
#include "particles.h"
#include "scripts.h"
#include <QJsonDocument>
#include <QRegularExpression>
#include <cmath>

namespace wpe::scene::audio {
namespace {
using pkg::Error;
using Obj=QJsonObject;
using Arr=QJsonArray;

constexpr auto Prefix="// WPE Audio 1 ";
void check(bool ok,const QString &message)
{
    if (!ok) throw Error(message);
}

QString num(double n) {return QString::number(n,'g',17);}
bool scalar(const QString &path)
{
    if (path=="/alpha" || path=="/brightness") return true;
    if (!path.startsWith("/effects/") || !path.contains("/constantshadervalues/")) return false;
    // Native audio band endpoints form an ordered integer pair. Driving
    // either independently with a floating point mapping is not safe.
    return !path.endsWith("/frequencymin") && !path.endsWith("/frequencymax");
}

Arr bounds(const QString &path,const Arr &effects)
{
    if (path=="/alpha") return {0,1};
    if (path=="/brightness") return {0,16};
    const auto parts=json::splitPointer(path);
    if (parts.size()!=6 || parts[0]!="effects" || parts[2]!="passes" || parts[4]!="constantshadervalues") return {};
    const auto pass=effects.at(parts[1].toInt()).toObject().value("passes").toArray().at(parts[3].toInt()).toObject();
    const auto range=pass.value("ranges").toObject().value(parts.last()).toArray();
    if (range.size()==2 && range[0].isDouble() && range[1].isDouble()) return range;
    return {-10000,10000};
}

QString refusal(const Obj &info,const Obj &managed,bool locked)
{
    if (locked) return "locked";
    if (!info.value("editable").toBool() || info.value("type")!="number") return "unsupported";
    if (info.value("bound").toBool()) return "user";
    if (info.value("animation").toBool()) return "animation";
    if (info.value("attached").toBool() && managed.isEmpty()) return "script";
    if (info.value("inputCount").toInt()) return "inputs";
    return {};
}

void validateRange(const Obj &response,const Arr &range)
{
    for (const auto &key : {"low","high"}) {
        const auto n=response.value(key).toDouble();
        check(range.size()==2 && n>=range[0].toDouble() && n<=range[1].toDouble(),"Audio output outside property range");
    }
}

Arr resolutions(const QString &code)
{
    Arr result;
    static const QRegularExpression audio(R"(\bengine\s*\.\s*registerAudioBuffers\s*\(\s*engine\s*\.\s*AUDIO_RESOLUTION_(16|32|64)\b)");
    auto matches=audio.globalMatch(code);
    while (matches.hasNext()) {
        const int n=matches.next().captured(1).toInt();
        if (!result.contains(n)) result.append(n);
    }
    return result;
}

Obj common(const Obj &layer,const QString &kind)
{
    return {{"id",layer.value("id")},{"name",layer.value("name").toString()},{"kind",kind}};
}

bool usesShader(const Arr &effects,Arr *out=nullptr,const Obj &layer={})
{
    bool found=false;
    for (const auto &v : effects) {
        const auto e=v.toObject();
        const auto passes=e.value("passes").toArray();
        for (int i=0;i<passes.size();++i) {
            const auto p=passes.at(i).toObject();
            if (!p.contains("audioBands")) continue;
            const auto combos=p.value("combos").toObject();
            const auto mode=combos.value("AUDIOPROCESSING");
            const bool enabled=mode.isUndefined() || mode.toInt(-1)!=0;
            if (!out && enabled) return true;
            if (!out) continue;
            found|=enabled;
            auto row=common(layer,"effect");
            row.insert("index",e.value("index"));
            row.insert("pass",i);
            row.insert("file",e.value("file"));
            row.insert("definition",e.value("definitionName"));
            row.insert("shader",p.value("shader"));
            if (!mode.isUndefined()) {
                const auto values=p.value("parameters").toObject();
                row.insert("first",values.value("frequencymin"));
                row.insert("last",values.value("frequencymax"));
                row.insert("bounds",values.value("audiobounds"));
            }
            row.insert("visible",e.value("visible"));
            row.insert("mode",mode);
            row.insert("state",!enabled ? "off" : !mode.isUndefined() ? "configured" :
                       combos.value("SOURCE").toInt(-1)==0 ? "external-requested" : "declared");
            const auto input=p.value("audioInput").toObject();
            if (!input.isEmpty()) {
                row.insert("audioInput",input);
                if (enabled && input.value("mode")=="external" && input.value("binding")=="project"
                    && input.value("editable").toBool()) row.insert("state","external-bound");
            }
            row.insert("bands",p.value("audioBands"));
            row.insert("resolution",p.value("combos").toObject().value("RESOLUTION"));
            row.insert("shape",p.value("combos").toObject().value("SHAPE"));
            row.insert("source",p.value("combos").toObject().value("SOURCE"));
            row.insert("barCount",p.value("parameters").toObject().value("Bar Count"));
            row.insert("bindings",p.value("bindings"));
            out->append(row);
        }
    }
    return found;
}

bool usesParticles(const Arr &nodes,Arr *out=nullptr,const Obj &layer={})
{
    bool found=false;
    for (const auto &n : nodes) {
        const auto node=n.toObject();
        for (const auto &section : {"emitter","initializer","operator","renderer"}) {
            const auto rows=node.value("definition").toObject().value(section).toArray();
            for (int i=0;i<rows.size();++i) {
                const auto r=rows.at(i).toObject();
                Obj parameters;
                for (auto it=r.constBegin();it!=r.constEnd();++it)
                    if (it.key().startsWith("audioprocessing")) parameters.insert(it.key(),it.value());
                if (parameters.isEmpty()) continue;
                const bool active=r.value("audioprocessingmode").toInt()>0;
                if (!out && active) return true;
                if (!out) continue;
                found|=active;
                auto row=common(layer,"particle");
                row.insert("node",node.value("node"));
                row.insert("file",node.value("file"));
                row.insert("element",r.value("name"));
                row.insert("section",section);
                row.insert("index",i);
                row.insert("state",active ? "configured" : "off");
                row.insert("parameters",parameters);
                out->append(row);
            }
        }
    }
    return found;
}
} // namespace

QString source(const Obj &response)
{
    static const QStringList keys{"bands","channel","first","last","aggregate","gain","low","high"};
    for (const auto &key : keys) check(response.contains(key),"Missing audio option: "+key);
    check(response.size()==keys.size(),"Unknown audio option");
    const int bands=response.value("bands").toInt(),first=response.value("first").toInt(-1),
              last=response.value("last").toInt(-1);
    const auto channel=response.value("channel").toString(),method=response.value("aggregate").toString();
    check(bands==16 || bands==32 || bands==64,"Expected 16, 32 or 64 audio bands");
    check(first>=0 && first<=last && last<bands,"Invalid audio band range");
    check(channel=="average" || channel=="stereo" || channel=="left" || channel=="right","Unknown audio channel");
    check(method=="peak" || method=="mean","Unknown audio aggregation");
    for (const auto &key : {"low","high","gain"}) {
        const auto v=response.value(key);
        check(v.isDouble() && std::isfinite(v.toDouble()) && std::abs(v.toDouble())<=10000,"Invalid audio level");
    }
    const auto gain=response.value("gain").toDouble();
    check(gain>=0 && gain<=100,"Gain must be between zero and 100");
    const auto low=num(response.value("low").toDouble()),high=num(response.value("high").toDouble());
    // The engine-provided average at 16/32 bands can differ from the
    // operation applied by the native bar shader to the two channel arrays.
    const auto sample=channel=="stereo" ? QString("(data.left[i] + data.right[i]) * 0.5") : QString("data[i]");
    auto code=QStringLiteral(R"JS('use strict';
const buffers = engine.registerAudioBuffers(engine.AUDIO_RESOLUTION_%1);
export function update(value) {
    const data = %2;
    let level = 0;
    for (let i = %3; i <= %4; ++i) {
        %5
    }
    const mix = Math.max(0, Math.min(1, level * %6 / %7));
    return (%8) * (1 - mix) + (%9) * mix;
}
)JS").arg(bands).arg(channel=="stereo" ? QString("buffers") : "buffers."+channel).arg(first).arg(last)
        .arg(method=="peak" ? "level = Math.max(level, "+sample+");" : "level += "+sample+";")
        .arg(num(gain)).arg(method=="peak" ? 1 : last-first+1).arg(low,high);
    return QString::fromLatin1(Prefix)+QString::fromUtf8(QJsonDocument(response).toJson(QJsonDocument::Compact))+'\n'+code;
}

Obj settings(const QString &code)
{
    // A matching first line is insufficient. Never adopt a hand-modified script.
    if (!code.startsWith(Prefix) || code.size()>2048) return {};
    const auto header=code.section('\n',0,0).mid(qstrlen(Prefix));
    const auto data=QJsonDocument::fromJson(header.toUtf8()).object();
    try {
        if (source(data)==code) return data;
    } catch (const Error &) {}
    return {};
}

void bind(Document &doc,qint64 id,const QString &path,const QJsonValue &response,const QString &expectedHash)
{
    check(scalar(path),"Select opacity, brightness or an existing numeric effect parameter");
    const auto info=script::describe(doc.get(id,"").toObject(),path);
    const auto managed=settings(info.value("script").toString());
    const auto why=refusal(info,managed,doc.locked(id));
    check(why.isEmpty(),"Audio binding would replace an existing controller: "+why);
    if (response.isNull()) {
        check(!managed.isEmpty(),"No WPE audio binding to detach");
        doc.editScript(id,path,QJsonValue::Null,{},expectedHash);
        return;
    }
    const auto params=response.toObject();
    const auto code=source(params);
    const auto effects=path.startsWith("/effects/") ? effectStack(doc,id).value("effects").toArray() : Arr{};
    validateRange(params,bounds(path,effects));
    doc.editScript(id,path,code,{},expectedHash);
}

bool needsAudio(Document &doc)
{
    const auto objects=doc.get({},"/objects").toArray();
    for (const auto &v : objects) {
        const auto layer=v.toObject();
        const auto id=layer.value("id").toInteger();
        if (!layer.value("effects").toArray().isEmpty() &&
            usesShader(effectStack(doc,id).value("effects").toArray())) return true;
        if (!layer.value("particle").isString()) continue;
        try {
            if (usesParticles(particles::hierarchy(doc,id))) return true;
        } catch (const Error &) { /* Read-only inventory reports incomplete or engine-only assets. */ }
    }
    return false;
}

Obj inspect(Document &doc,ObjectId id,const QString &root)
{
    AssetCatalog catalog(doc,root);
    const auto objects=id ? Arr{doc.get(id,"")} : doc.get({},"/objects").toArray();
    Arr consumers,targets,issues;
    static const QRegularExpression registration(R"(\bengine\s*\.\s*registerAudioBuffers\s*\()");
    for (const auto &v : objects) {
        const auto layer=v.toObject();
        const auto layerId=layer.value("id").toInteger();
        const bool locked=doc.locked(layerId);
        Arr effects;
        if (!layer.value("effects").toArray().isEmpty()) {
            effects=effectStack(doc,layerId,root.isEmpty() ? nullptr : &catalog).value("effects").toArray();
            usesShader(effects,&consumers,layer);
        }
        for (const auto &t : script::targets(layer)) {
            const auto info=t.toObject();
            const auto path=info.value("path").toString();
            const auto value=info.value("implicit").toBool() ? QJsonValue(1) : json::at(layer,json::splitPointer(path));
            const auto code=value.toObject().value("script").toString();
            const auto managed=settings(code);
            if (registration.match(code).hasMatch()) {
                auto row=common(layer,"script");
                row.insert("path",path);
                row.insert("bands",resolutions(code));
                row.insert("managed",!managed.isEmpty());
                row.insert("state",managed.isEmpty() ? "declared" : "configured");
                consumers.append(row);
            }
            if (!scalar(path) || info.value("type")!="number") continue;
            auto target=common(layer,"number");
            target.insert("path",path);
            target.insert("fallback",value.isObject() ? value.toObject().value("value") : value);
            target.insert("range",bounds(path,effects));
            target.insert("reason",refusal(info,managed,locked));
            target.insert("sha256",info.value("sha256"));
            if (!managed.isEmpty()) target.insert("response",managed);
            targets.append(target);
        }
        if (layer.value("particle").isString()) {
            try {
                usesParticles(particles::hierarchy(doc,layerId,root),&consumers,layer);
            } catch (const Error &e) {
                issues.append(Obj{{"id",layerId},{"kind","particle"},{"reason",QString::fromUtf8(e.what())}});
            }
        }
        check(targets.size()+consumers.size()<=32768,"Too many audio fields. Select a layer");
    }
    return {{"consumers",consumers},{"targets",targets},{"issues",issues}};
}
} // namespace wpe::scene::audio
