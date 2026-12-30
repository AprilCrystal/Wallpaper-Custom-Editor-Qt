// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "audiosource.h"
#include "authoring.h"
#include "texture/texture.h"
#include <QCryptographicHash>
#include <QJsonArray>

namespace wpe::scene::audio {
namespace {
using Obj=QJsonObject;
using Val=QJsonValue;
using pkg::Error;
const QString flag="HasExternalAudioBuffer";
constexpr int slot=1;

bool absent(const Val &v) { return v.isUndefined() || v.isNull(); }

bool literalFlag(const Val &value)
{
    return absent(value) || value.toInt(-1)==0 || value.toInt(-1)==1;
}

QString pathFor(const QString &name)
{
    return "materials/"+name+".tex";
}

QString selectTexture(const Document &doc,const QString &entry)
{
    if (!entry.startsWith("materials/") || !entry.endsWith(".tex") || entry.size()<=14 ||
        entry.contains('\\')) throw Error("Expected materials/<name>.tex");
    pkg::checkRelativePaths({entry});
    const auto name=entry.mid(10,entry.size()-14);
    if (name.startsWith("_rt_",Qt::CaseInsensitive)) throw Error("Reserved render target name");
    for (const auto &file : doc.assets().entries()) {
        if (file.path!=entry) continue;
        // The editor is binding user data. A renamed or malformed file must
        // not be handed to the player merely because it has a TEX extension.
        texture::Store reader(doc.assets());
        if (reader.image(entry).isNull()) throw Error("Unreadable spectrum texture");
        return name;
    }
    throw Error("Unknown project spectrum texture");
}

QString importTexture(Document &doc,const QString &path,QMap<QString,QByteArray> &files)
{
    const auto data=imageTexture(path);
    const auto digest=QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex();
    const auto name="wpe_audio/"+QString::fromLatin1(digest.left(24));
    const auto key=pathFor(name);
    for (const auto &entry : doc.assets().entries()) {
        if (entry.path.compare(key,Qt::CaseInsensitive)) continue;
        if (entry.path!=key || entry.size!=data.size() || doc.assets().readEntry(key,data.size())!=data)
            throw Error("Spectrum texture conflicts with a project asset");
        return name;
    }
    files.insert(key,data);
    return name;
}
} // namespace

bool externalSampler(const QString &variable,const Obj &meta)
{
    // SOURCE by itself is not sufficient. It can refer to unrelated
    // features in other effects. Only expose the supported convention.
    return variable=="g_Texture1" && meta.value("material")=="externalAudioBuffer" &&
           meta.value("combo")==flag && meta.value("require").toObject().value("SOURCE").toInt(-1)==0 &&
           !meta.value("hidden").toBool() && meta.value("mode").toString().isEmpty();
}

Obj sourceInfo(const Document &doc,const Obj &pass,const Obj &material,
               const Obj &route,const Obj &combos)
{
    const int selector=combos.value("SOURCE").toInt(-1);
    const auto textures=pass.value("textures");
    const auto defaults=material.value("textures");
    const auto value=textures.toArray().at(slot);
    const auto fallback=defaults.toArray().at(slot);
    const bool overridden=!value.toString().isEmpty();
    const auto name=overridden ? value.toString() : fallback.toString();
    QString binding="unassigned",reason,entry;
    if (!name.isEmpty()) {
        if (name.startsWith("_rt_",Qt::CaseInsensitive)) binding="runtime";
        else {
            binding="unresolved";
            const auto lookup=pathFor(name);
            for (const auto &file : doc.assets().entries())
                if (file.path.compare(lookup,Qt::CaseInsensitive)==0) {
                    binding="project";
                    entry=file.path;
                    break;
                }
        }
    }
    for (const auto &v : route.value("bind").toArray())
        if (v.toObject().value("index").toInt(-1)==slot) {
            binding="route";
            reason="route";
        }
    // Dynamic/object bindings cannot be converted to constants or cleared.
    for (const auto &layer : {material,pass}) {
        const auto settings=layer.value("combos");
        const auto fields=settings.toObject();
        const auto inputs=layer.value("textures");
        const auto item=inputs.toArray().at(slot);
        if ((!absent(settings) && !settings.isObject()) || !literalFlag(fields.value("SOURCE")) ||
            !literalFlag(fields.value(flag)) || (!absent(inputs) && !inputs.isArray()) ||
            (!absent(item) && !item.isString())) reason="controlled";
    }
    if (binding=="runtime") reason="runtime";
    if (selector!=0 && selector!=1) reason="controlled";
    Obj result{{"slot",slot},{"mode",selector==0 ? "external" : selector==1 ? "internal" : "controlled"},{"binding",binding},
               {"editable",reason.isEmpty()},{"overridden",overridden},{"texture",name}};
    if (!entry.isEmpty()) result.insert("entry",entry);
    if (!reason.isEmpty()) result.insert("reason",reason);
    const auto flags=pass.value("combos").toObject();
    if (flags.value(flag).isDouble()) result.insert("explicitFlag",flags.value(flag));
    return result;
}

void validateSwitch(const Document &doc,const Obj &input,int source)
{
    if (!input.value("editable").toBool()) throw Error("Cannot replace a routed or controlled audio input");
    if (source==1) return;
    if (source!=0 || input.value("entry").toString().isEmpty())
        throw Error("Bind a spectrum texture with effect_audio_source before enabling this input");
    selectTexture(doc,input.value("entry").toString());
}

void changeSource(Document &doc,Obj &pass,const Obj &input,const Obj &args,QMap<QString,QByteArray> &files)
{
    if (input.isEmpty()) throw Error("This pass does not declare a supported external audio input");
    if (!input.value("editable").toBool()) throw Error("Cannot replace a routed or controlled audio input");
    const auto mode=args.value("mode").toString();
    const int sources=int(args.contains("path"))+int(args.contains("texture"));
    if ((mode!="internal" && mode!="external" && mode!="clear") ||
        (mode!="external" && sources) || sources>1) throw Error("Choose one spectrum source");
    auto flags=pass.value("combos").toObject();
    if (mode=="external") {
        QString name;
        if (args.contains("path")) name=importTexture(doc,args.value("path").toString(),files);
        else {
            const auto entry=args.contains("texture") ? args.value("texture") : input.value("entry");
            if (entry.toString().isEmpty()) throw Error("Select an existing spectrum texture or import a data image");
            name=selectTexture(doc,entry.toString());
        }
        if (sources) {
            auto textures=pass.value("textures").toArray();
            while (textures.size()<=slot) textures.append(Val::Null);
            textures.replace(slot,name);
            pass.insert("textures",textures);
        }
        flags.insert(flag,1);
    } else if (mode=="clear") {
        auto textures=pass.value("textures").toArray();
        if (textures.size()>slot) {
            textures.replace(slot,Val::Null);
            pass.insert("textures",textures);
        }
        flags.remove(flag);
    }
    // Switching to engine audio intentionally keeps the dormant override.
    flags.insert("SOURCE",mode=="external" ? 0 : 1);
    pass.insert("combos",flags);
}
} // namespace wpe::scene::audio
