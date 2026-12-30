// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "components.h"
#include "effects.h"
#include "authoring.h"
#include "audiosource.h"
#include "assets.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <cmath>

namespace wpe::scene {
namespace {
using pkg::Error;
QJsonValue plain(QJsonValue v) { return v.isObject() ? v.toObject().value("value") : v; }
void assign(QJsonObject &object, const QString &key, QJsonValue value)
{
    const auto old=object.value(key);
    if (old.isObject()) {
        auto wrapper=old.toObject();
        if (!wrapper.contains("value")) throw Error("Cannot replace an unknown binding");
        wrapper.insert("value",value);
        object.insert(key,wrapper);
    } else object.insert(key,value);
}

struct Pass {
    QJsonObject values, ranges, combos, options, bindings;
    QString definitionName, shaderName, materialName;
    QJsonObject definition;
    QJsonArray materialTextures;
    QSet<int> audioBands;
    bool external=false;
    QJsonObject audioInput;
    QMap<int,QJsonObject> masks;

    void inspect(const QByteArray &shader)
    {
        static const QRegularExpression spectrum(R"(\bg_AudioSpectrum(16|32|64)(?:Left|Right)\b)");
        static const QRegularExpression comments(R"(/\*[\s\S]*?\*/|//[^\r\n]*)");
        auto uses=spectrum.globalMatch(QString::fromUtf8(shader).replace(comments," "));
        while (uses.hasNext()) audioBands.insert(uses.next().captured(1).toInt());
        static const QRegularExpression uniform(
            R"(^uniform\s+(float|vec[234]|sampler2D)\s+(\w+)\s*;\s*//\s*(\{.*\})$)");
        static const QRegularExpression combo(R"(^//\s*\[COMBO\]\s*(\{.*\})$)");
        for (const auto &raw : shader.split('\n')) {
            const auto line=QString::fromUtf8(raw).trimmed();
            const auto flag=combo.match(line);
            if (flag.hasMatch()) {
                const auto meta=QJsonDocument::fromJson(flag.captured(1).toUtf8()).object();
                const auto key=meta.value("combo").toString();
                const bool audio=key=="AUDIOPROCESSING" && meta.value("type")=="audioprocessingoptions";
                if (key.isEmpty() || !meta.value("default").isDouble() || (meta.value("type")!="options" && !audio)) continue;
                auto choices=meta.value("options").toObject();
                if (audio) choices={{"Off",0},{"Left",1},{"Right",2},{"Center",3}};
                if (choices.isEmpty()) choices={{"关",0},{"开",1}};
                options.insert(key,choices);
                combos.insert(key,meta.value("default"));
                continue;
            }
            const auto match=uniform.match(line);
            if (!match.hasMatch()) continue;
            const auto meta=QJsonDocument::fromJson(match.captured(3).toUtf8()).object();
            const auto type=match.captured(1);
            if (type=="sampler2D") {
                const auto mode=meta.value("mode").toString();
                const auto var=match.captured(2);
                if (audio::externalSampler(var,meta)) external=true;
                const int slot=var.mid(9).toInt();
                if (var.startsWith("g_Texture") && slot>0 && slot<16 && (mode=="opacitymask" || mode=="flowmask"))
                    masks.insert(slot,{{"slot",slot},{"mode",mode},{"combo",meta.value("combo").toString()},
                                       {"default",meta.value("default").toString()}});
                continue;
            }
            const auto key=meta.value("material").toString();
            if (key.isEmpty() || meta.value("hidden").toBool()) continue;
            auto value=meta.value("default");
            if (value.isString()) {
                auto s=value.toString().replace(',',' ').simplified();
                bool ok=false;
                const auto n=s.toDouble(&ok);
                value=ok && type=="float" ? QJsonValue(n) : QJsonValue(s);
            }
            if (value.isDouble() || value.isString()) values.insert(key,value);
            if (meta.value("range").toArray().size()==2) ranges.insert(key,meta.value("range"));
        }
    }

    Pass(const Document &doc, const QJsonObject &effect, int index,const AssetCatalog *library=nullptr)
    {
        const auto pass=effect.value("passes").toArray().at(index).toObject();
        // Project data wins even if a local library provides a newer copy.
        auto read=[&](const QString &name) {
            if (library) {
                bool present=false;
                for (const auto &entry : doc.assets().entries())
                    if (entry.path.compare(name,Qt::CaseInsensitive)==0) {present=true;break;}
                if (!present) return library->supplement(name,1024*1024);
            }
            return doc.assets().readEntry(name,1024*1024);
        };
        QJsonObject material;
        try {
            const auto name=effect.value("file").toString();
            definition=effectDefinition(read(name),name);
            definitionName=definition.value("name").toString();
            materialName=definition.value("passes").toArray().at(index).toObject().value("material").toString();
            if (!materialName.isEmpty()) {
                material=QJsonDocument::fromJson(read(materialName)).object().value("passes").toArray().at(0).toObject();
                shaderName=material.value("shader").toString();
                materialTextures=material.value("textures").toArray();
                const auto shader="shaders/"+shaderName;
                for (auto suffix : {".frag",".vert"}) {
                    try { inspect(read(shader+suffix)); } catch (const Error &) {}
                }
                const auto base=material.value("constantshadervalues").toObject();
                for (auto it=base.begin();it!=base.end();++it)
                    if (it->isString() || it->isDouble()) values.insert(it.key(),it.value());
                const auto defaults=material.value("combos").toObject();
                for (auto it=defaults.begin();it!=defaults.end();++it)
                    if (options.contains(it.key())) combos.insert(it.key(),it.value());
            }
        } catch (const Error &) { /* Existing overrides remain editable without shader metadata. */ }
        const auto constants=pass.value("constantshadervalues").toObject();
        for (auto it=constants.begin(); it!=constants.end(); ++it) {
            const auto wrapper=it.value().toObject();
            if (wrapper.contains("script")) bindings.insert(it.key(),"script");
            else if (wrapper.contains("user")) bindings.insert(it.key(),"user");
            const auto v=plain(it.value());
            if (v.isDouble() || v.isString()) values.insert(it.key(),v);
            else values.remove(it.key());
        }
        const auto flags=pass.value("combos").toObject();
        for (auto it=flags.begin(); it!=flags.end(); ++it)
            if (options.contains(it.key())) combos.insert(it.key(),plain(it.value()));
        if (external && !audioBands.isEmpty() && options.contains("SOURCE") && !masks.contains(1))
            audioInput=audio::sourceInfo(doc,pass,material,definition.value("passes").toArray().at(index).toObject(),combos);
        const auto textures=pass.value("textures").toArray();
        for (int slot=1; slot<textures.size() && slot<16; ++slot)
            if ((slot!=1 || audioInput.isEmpty()) && !masks.contains(slot) && textures.at(slot).toString().startsWith("masks/"))
                masks.insert(slot,{{"slot",slot},{"mode","mask"}});
        for (auto it=masks.begin(); it!=masks.end(); ++it) {
            const auto tex=textures.at(it.key()).toString();
            it.value().insert("texture",tex);
            it.value().insert("active",!tex.isEmpty() && tex!=it.value().value("default").toString());
        }
    }

    QJsonObject describe() const
    {
        QJsonArray list;
        for (const auto &mask : masks) list.append(mask);
        QJsonObject info{{"bindings",bindings},{"parameters",values},{"ranges",ranges},{"options",options},{"combos",combos},{"masks",list}};
        if (!audioBands.isEmpty()) {
            QJsonArray choices;
            for (int b : {16,32,64}) if (audioBands.contains(b)) choices.append(b);
            info.insert("audioBands",choices);
        }
        if (!audioInput.isEmpty()) info.insert("audioInput",audioInput);
        if (!materialTextures.isEmpty()) info.insert("materialTextures",materialTextures);
        if (!materialName.isEmpty()) info.insert("material",materialName);
        if (!shaderName.isEmpty()) info.insert("shader",shaderName);
        return info;
    }

    void update(const Document &doc, QJsonObject &pass, const QJsonObject &args) const
    {
        const auto changes=args.value("parameters").toObject();
        auto constants=pass.value("constantshadervalues").toObject();
        for (auto it=changes.begin(); it!=changes.end(); ++it) {
            const auto key=it.key();
            const auto old=values.value(key);
            if (!values.contains(key) || old.type()!=it.value().type()) throw Error("Unknown parameter or type mismatch: "+key);
            const auto range=ranges.value(key).toArray();
            auto check=[&](double n){
                if (!std::isfinite(n) || (range.size()==2 && (n<range.at(0).toDouble() || n>range.at(1).toDouble())))
                    throw Error("Parameter out of range: "+key);
            };
            if (old.isDouble()) check(it.value().toDouble());
            else {
                const auto parts=it.value().toString().simplified().split(' ');
                if (parts.size()!=old.toString().simplified().split(' ').size() || parts.size()>4)
                    throw Error("Invalid vector length: "+key);
                for (const auto &part : parts) {
                    bool ok=false;
                    check(part.toDouble(&ok));
                    if (!ok) throw Error("Expected numeric vector: "+key);
                }
            }
            assign(constants,key,it.value());
        }
        if (options.contains("AUDIOPROCESSING") && (changes.contains("frequencymin") || changes.contains("frequencymax") ||
            args.value("combos").toObject().value("AUDIOPROCESSING").toInt()>0)) {
            const int first=changes.value("frequencymin").toInt(values.value("frequencymin").toInt(0));
            const int last=changes.value("frequencymax").toInt(values.value("frequencymax").toInt(1));
            for (auto key : {"frequencymin","frequencymax"}) {
                const auto v=changes.contains(key) ? changes.value(key) : values.value(key);
                if (!v.isUndefined() && (v.toInt(-1)<0 || v.toInt()>15)) throw Error("Expected audio band index 0..15");
            }
            if (first>last) throw Error("Audio start band cannot exceed end band");
        }
        if (options.contains("AUDIOPROCESSING") && changes.contains("audiobounds")) {
            const auto b=changes.value("audiobounds").toString().simplified().split(' ');
            if (b.size()!=2 || b[0].toDouble()<0 || b[1].toDouble()>1 || b[0].toDouble()>=b[1].toDouble())
                throw Error("Expected increasing audio bounds within 0..1");
        }
        if (!changes.isEmpty()) pass.insert("constantshadervalues",constants);
        const auto requested=args.value("combos").toObject();
        auto flags=pass.value("combos").toObject();
        for (auto it=requested.begin(); it!=requested.end(); ++it) {
            bool valid=false;
            for (const auto &choice : options.value(it.key()).toObject())
                if (choice==it.value() && it.value().isDouble()) valid=true;
            if (!valid) throw Error("Invalid shader option: "+it.key());
            if (it.key()=="SOURCE" && !audioInput.isEmpty())
                audio::validateSwitch(doc,audioInput,it.value().toInt(-1));
            assign(flags,it.key(),it.value());
        }
        if (!requested.isEmpty()) pass.insert("combos",flags);
    }
};
} // namespace

QJsonObject effectStack(const Document &doc, qint64 id,const AssetCatalog *library)
{
    const auto layer=doc.get(id,"").toObject();
    QJsonArray result;
    bool hasAudioInput=false;
    for (const auto &v : layer.value("effects").toArray()) {
        const auto e=v.toObject();
        QJsonArray passes;
        QJsonObject item{{"file",e.value("file")},{"name",e.value("name")},{"id",e.value("id")},
                         {"visible",plain(e.value("visible")).toBool(true)},{"index",result.size()}};
        const auto overrides=e.value("passes").toArray();
        for (int i=0;i<overrides.size();++i) {
            const Pass pass(doc,e,i,library);
            if (!i) {
                item.insert("definitionName",pass.definitionName);
                if (!pass.definition.isEmpty()) {
                    item.insert("fbos",pass.definition.value("fbos").toArray());
                    try {
                        const auto routes=effectRoutes(pass.definition,true);
                        item.insert("routes",routes);
                        if (routes.size()!=overrides.size()) item.insert("routeIssue","Pass count mismatch");
                    } catch (const Error &err) {
                        item.insert("routeIssue",QString::fromUtf8(err.what()));
                    }
                }
            }
            if (!pass.audioInput.isEmpty()) hasAudioInput=true;
            passes.append(pass.describe());
        }
        item.insert("passes",passes);
        result.append(item);
    }
    QJsonArray textures,audioTextures;
    for (const auto &entry : doc.assets().entries()) {
        if (entry.path.startsWith("materials/masks/") && entry.path.endsWith(".tex"))
            textures.append(entry.path.mid(10,entry.path.size()-14));
        if (hasAudioInput && entry.path.startsWith("materials/") && entry.path.endsWith(".tex")
            && !entry.path.startsWith("materials/_rt_",Qt::CaseInsensitive)) audioTextures.append(entry.path);
    }
    QJsonObject stack{{"id",id},{"image",plain(layer.value("image")).isString()},{"text",plain(layer.value("text")).isString()},{"textures",textures},{"effects",result},{"particle",particleParameters(layer)},{"follow",followsCursor(layer)},
            {"canFollow",!layer.contains("parent") && (layer.value("origin").isString() || followsCursor(layer))}};
    if (hasAudioInput) stack.insert("audioTextures",audioTextures);
    return stack;
}

static void updateStack(Document &doc,QJsonArray &stack,QMap<QString,QByteArray> &files,
                        const QString &op,const QJsonObject &args,const QImage &painted)
{
    const int index=args.value("index").toInt(-1);
    if (index<0 || index>=stack.size() || !stack.at(index).isObject()) throw Error("Invalid effect index");
    if (op=="effect_remove") stack.removeAt(index);
    else if (op=="effect_move") {
        const int to=args.value("to").toInt(-1);
        if (to<0 || to>=stack.size()) throw Error("Invalid effect destination");
        const auto value=stack.takeAt(index);
        stack.insert(to,value);
    } else {
        auto effect=stack.at(index).toObject();
        if (op=="effect_update" && args.contains("visible")) assign(effect,"visible",args.value("visible"));
        if (op=="effect_mask" || op=="effect_audio_source" || !args.value("parameters").toObject().isEmpty() || !args.value("combos").toObject().isEmpty()) {
            const int p=args.value("pass").toInt(0);
            auto passes=effect.value("passes").toArray();
            if (!passes.at(p).isObject()) throw Error("Invalid effect pass");
            auto pass=passes.at(p).toObject();
            for (const auto key : {"constantshadervalues","combos"}) {
                auto field=pass.value(key);
                if (!field.isUndefined() && !field.isNull() && !field.isObject())
                    throw Error("Malformed shader override: "+QString(key));
            }
            const Pass spec(doc,effect,p);
            if (op=="effect_update") spec.update(doc,pass,args);
            else if (op=="effect_audio_source") audio::changeSource(doc,pass,spec.audioInput,args,files);
            else if (op=="effect_mask") {
                const int slot=args.value("slot").toInt(-1);
                const auto mask=spec.masks.value(slot);
                if (mask.isEmpty()) throw Error("Choose a mask slot declared in this pass");
                const bool clear=args.value("clear").toBool();
                if (int(clear)+args.contains("path")+args.contains("texture")+int(!painted.isNull())!=1)
                    throw Error("Choose one mask source or clear");
                QString texture=mask.value("default").toString();
                if (!clear) {
                    if (!painted.isNull() || args.contains("path")) {
                        auto data=painted.isNull() ? imageTexture(args.value("path").toString()) : maskTexture(painted);
                        const auto hash=QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex();
                        texture="masks/wpe_"+QString::fromLatin1(hash.left(24));
                        const auto key="materials/"+texture+".tex";
                        bool reuse=false;
                        for (const auto &entry : doc.assets().entries()) {
                            if (entry.path!=key) continue;
                            if (entry.size!=data.size() || doc.assets().readEntry(key,data.size())!=data)
                                throw Error("Mask asset conflict");
                            reuse=true;
                        }
                        if (!reuse) files.insert(key,std::move(data));
                    } else {
                        texture=args.value("texture").toString();
                        bool found=false;
                        for (const auto &entry : doc.assets().entries())
                            if (entry.path=="materials/"+texture+".tex") found=true;
                        if (!texture.startsWith("masks/") || !found) throw Error("Unknown project mask");
                    }
                }
                const auto source=pass.value("textures");
                if (!source.isUndefined() && !source.isNull() && !source.isArray())
                    throw Error("Malformed texture bindings");
                auto textures=source.toArray();
                while (textures.size()<=slot) textures.append(QJsonValue::Null);
                if (!textures.at(slot).isString() && !textures.at(slot).isNull())
                    throw Error("Cannot replace a bound mask");
                textures.replace(slot,texture.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(texture));
                pass.insert("textures",textures);
                const auto combo=mask.value("combo").toString();
                if (!combo.isEmpty()) {
                    auto flags=pass.value("combos").toObject();
                    assign(flags,combo,clear?0:1);
                    pass.insert("combos",flags);
                }
            } else throw Error("Unknown effect command");
            passes.replace(p,pass);
            effect.insert("passes",passes);
        } else if (op!="effect_update" || !args.contains("visible")) throw Error("Provide an effect change");
        stack.replace(index,effect);
    }
}

void editEffect(Document &doc,qint64 id,const QString &op,const QJsonObject &args,const QImage &painted)
{
    auto stack=doc.get(id,"").toObject().value("effects").toArray();
    QMap<QString,QByteArray> files;
    updateStack(doc,stack,files,op,args,painted);
    doc.editComponent(id,"effects",stack,files);
}

void editEffects(Document &doc,qint64 id,const QJsonArray &steps)
{
    if (steps.isEmpty() || steps.size()>256) throw Error("Expected 1 to 256 pass changes");
    if (doc.locked(id)) throw Error("Layer is locked");
    // Validate the whole series on a detached stack. Even a later failure
    // leaves the scene, undo/redo cursor, assets and player untouched.
    auto stack=doc.get(id,"").toObject().value("effects").toArray();
    QMap<QString,QByteArray> files;
    for (const auto &step : steps) updateStack(doc,stack,files,"effect_update",step.toObject(),{});
    doc.editComponent(id,"effects",stack);
}
} // namespace wpe::scene
