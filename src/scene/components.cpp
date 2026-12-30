// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "components.h"
#include "assets.h"
#include "authoring.h"
#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>
#include <cmath>

namespace wpe::scene {
namespace {
using pkg::Error;
using Files = QMap<QString, QByteArray>;
constexpr int Limit = 1024 * 1024;
const QString cursorScript = "'use strict';\nexport function update(value) {\n"
    "    value.x = input.cursorWorldPosition.x;\n    value.y = input.cursorWorldPosition.y;\n    return value;\n}";
const QJsonObject defaults{{"size",1},{"count",1},{"rate",1},{"speed",1},{"lifetime",1},{"alpha",1},{"colorn","1 1 1"}};

QByteArray read(const QString &dir, const QString &name)
{
    QFile file(QDir(dir).filePath(name));
    pkg::openAssetInput(file);
    if (QDir(dir).relativeFilePath(QFileInfo(file).canonicalFilePath()) != name ||
        file.size() < 1 || file.size() > Limit) throw Error("Invalid component dependency: " + name);
    const auto data = file.read(Limit+1);
    if (data.size() != file.size() || !data.isValidUtf8() || data.contains('\0'))
        throw Error("Expected a UTF-8 component: " + name);
    return data;
}

QByteArray bytes(const QJsonObject &obj) { return QJsonDocument(obj).toJson(QJsonDocument::Compact); }

QJsonObject audio(const QString &root, Files &files, qint64 id)
{
    // The compatibility library ships the shader pair, but no layer or material.
    const QString shader = "wpe/Simple_Audio_Bars";
    const auto material = "materials/" + shader + ".json";
    const auto definition = "effects/" + shader + "/effect.json";
    QJsonArray deps{material};
    for (auto ext : {".frag",".vert"}) {
        const auto src = QString("zcompat/scene/shaders/2084198056/Simple_Audio_Bars") + ext;
        const auto name = "shaders/" + shader + ext;
        const auto data = read(root,src);
        if (!data.contains("void main")) throw Error("Incomplete audio shader");
        files.insert(name,data);
        deps.append(name);
    }
    QJsonObject pass{{"shader",shader},{"blending","normal"},{"cullmode","nocull"},
                     {"depthtest","disabled"},{"depthwrite","disabled"}};
    files.insert(material,bytes({{"passes",QJsonArray{pass}}}));
    files.insert(definition,bytes({{"version",1},{"name","Simple Audio Bars"},{"group","localeffects"},
                                  {"passes",QJsonArray{QJsonObject{{"material",material}}}},{"dependencies",deps}}));
    const QJsonObject constants{{"Bar Count",32},{"Bar Color","1 1 1"},{"Bar Spacing",0.1},
                                {"Lower/Upper Bar Bounds","0 1"},{"ui_editor_properties_opacity",1}};
    const QJsonObject settings{{"id",id+2},{"constantshadervalues",constants},
                               {"combos",QJsonObject{{"RESOLUTION",32},{"SHAPE",0},{"TRANSPARENCY",1}}}};
    const QJsonObject effect{{"file",definition},{"name",""},{"id",id+1},{"visible",true},{"passes",QJsonArray{settings}}};
    return {{"image","models/util/composelayer.json"},{"alignment","center"},{"alpha",1},{"color","1 1 1"},
            {"solid",true},{"copybackground",true},{"size","600 300"},{"name","音频条 · Simple Audio Bars"},
            {"effects",QJsonArray{effect}}};
}

QJsonObject preset(const QString &directory, const QJsonObject &variant, Files &files)
{
    const auto objects = variant.value("objects").toArray();
    const auto layer = objects.at(0).toObject();
    const auto deps = variant.value("dependencies").toArray();
    if (objects.size()!=1 || !layer.contains("particle") || deps.isEmpty() || deps.size()>32)
        throw Error("Expected a single particle preset");
    static const QRegularExpression allowed(R"(^(particles|materials)/[a-zA-Z0-9_/-]+\.json$)");
    for (const auto &dependency : deps) {
        const auto key = dependency.toString();
        if (!allowed.match(key).hasMatch() || key.contains("//")) throw Error("Invalid preset path");
        files.insert(key,read(directory,key));
    }
    if (!files.contains(layer.value("particle").toString())) throw Error("Missing particle definition");
    for (auto it=files.cbegin(); it!=files.cend(); ++it) {
        const auto spec = json::object(it.value(),it.key());
        if (!it.key().startsWith("particles/")) continue;
        if (!files.contains(spec.value("material").toString())) throw Error("Missing particle material");
        for (const auto &child : spec.value("children").toArray())
            if (!files.contains(child.toObject().value("name").toString())) throw Error("Missing child particle");
    }
    // Only import transform data. Do not take IDs, parents or scripts from the template.
    QJsonObject result;
    for (auto key : {"name","particle","angles","scale"})
        if (layer.value(key).isString()) result.insert(key,layer.value(key));
    return result;
}

QJsonArray enumerate(const QString &selected, const QString &wanted, Files &target, qint64 id)
{
    if (selected.trimmed().isEmpty()) throw Error("Select the Wallpaper Engine assets directory");
    const auto root = AssetCatalog::libraryDirectory(selected);
    QJsonArray found;
    auto candidate = [&](const QString &name, const QString &kind, auto load) {
        if (!wanted.isEmpty() && name!=wanted) return;
        try {
            Files files;
            auto layer = load(files);
            if (wanted.isEmpty())
                found.append(QJsonObject{{"name",name},{"kind",kind},{"title",layer.value("name")},{"files",files.size()}});
            else {
                target = std::move(files);
                found.append(layer);
            }
        } catch (const Error &) { if (!wanted.isEmpty()) throw; }
    };
    candidate("audio-bars","audio",[&](Files &f){ return audio(root,f,id); });
    candidate("particle-basic","particle",[&](Files &f){
        const QString key="particles/example.json";
        const auto data=read(root,key);
        const auto def=json::object(data,key);
        if (def.value("material")!="materials/particle/halo.json" || def.value("emitter").toArray().isEmpty() ||
            def.value("initializer").toArray().isEmpty() || !def.value("children").toArray().isEmpty())
            throw Error("Invalid base particle preset");
        read(root,"materials/particle/halo.json");
        f.insert(key,data);
        return QJsonObject{{"name","基础粒子"},{"particle",key}};
    });
    candidate("cursor-follow","cursor",[&](Files &f){
        const QString key = "particles/examplecursorfollow.json";
        const auto data = read(root,key);
        if (json::object(data,key).value("material")!="materials/particle/halo.json") throw Error("Invalid cursor preset");
        read(root,"materials/particle/halo.json");
        f.insert(key,data);
        return QJsonObject{{"name","鼠标跟随 · 光晕"},{"particle",key}};
    });
    if (QFileInfo::exists(root+"/presets")) {
        const QDir presets(AssetCatalog::libraryDirectory(root+"/presets"));
        for (const auto &group : presets.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            if (!wanted.isEmpty() && !wanted.startsWith(group+"/")) continue;
            const auto dir = presets.filePath(group);
            try {
                const auto variants = json::object(read(dir,"preset.json"),group).value("variants").toArray();
                for (int i=0; i<variants.size() && i<256; ++i)
                    candidate(group+"/"+QString::number(i),group=="interactive" ? "cursor" : "particle",
                              [&](Files &f){ return preset(dir,variants.at(i).toObject(),f); });
            } catch (const Error &) { if (!wanted.isEmpty()) throw; }
        }
    }
    return found;
}
} // namespace

QJsonArray componentList(const QString &root)
{
    Files ignored;
    return enumerate(root,{},ignored,0);
}

QJsonObject addComponent(Document &doc, const QString &root, const QString &name)
{
    if (name.isEmpty()) throw Error("Choose a component");
    const auto id = nextObjectId(doc);
    Files files;
    auto layer = enumerate(root,name,files,id).at(0).toObject();
    if (layer.isEmpty()) throw Error("Unavailable native component: " + name);
    const auto projection = doc.get({},"").toObject().value("general").toObject().value("orthogonalprojection").toObject();
    layer.insert("origin",QString("%1 %2 0").arg(projection.value("width").toDouble(1920)/2)
                                           .arg(projection.value("height").toDouble(1080)/2));
    layer.insert("id",id);
    for (const auto &entry : doc.assets().entries()) {
        for (auto it=files.begin(); it!=files.end(); ++it) {
            if (it.key().compare(entry.path,Qt::CaseInsensitive)!=0) continue;
            if (it.key()!=entry.path || entry.size!=it.value().size() || doc.assets().readEntry(entry.path,Limit)!=it.value())
                throw Error("Component dependency conflicts with project: " + entry.path);
            files.erase(it);
            break;
        }
    }
    doc.appendLayer(layer,files);
    return {{"id",id},{"name",name},{"addedFiles",files.size()}};
}

QJsonObject particleParameters(const QJsonObject &layer)
{
    if (!layer.contains("particle")) return {};
    auto result = defaults;
    const auto overrides = layer.value("instanceoverride").toObject();
    for (auto it=result.begin(); it!=result.end(); ++it) {
        auto v=overrides.value(it.key());
        if (v.isObject()) v=v.toObject().value("value");
        if (!v.isUndefined()) it.value()=v;
    }
    return result;
}

void updateParticle(Document &doc, qint64 id, const QJsonObject &params)
{
    const auto layer = doc.get(id,"").toObject();
    const auto existing = layer.value("instanceoverride");
    if (!layer.contains("particle") || params.isEmpty() || (!existing.isNull() && !existing.isUndefined() && !existing.isObject()))
        throw Error("Expected a particle and instance parameters");
    auto values = existing.toObject();
    if (!values.contains("id")) values.insert("id",nextObjectId(doc));
    for (auto it=params.begin(); it!=params.end(); ++it) {
        const auto key=it.key();
        if (!defaults.contains(key)) throw Error("Unknown particle parameter: "+key);
        const bool color=key=="colorn";
        const auto parts=it.value().toString().simplified().split(' ');
        if (color && parts.size()!=3) throw Error("Expected RGB vector");
        for (int i=0; i<(color?3:1); ++i) {
            bool ok=it.value().isDouble();
            const double n=color ? parts.at(i).toDouble(&ok) : it.value().toDouble();
            if (!ok || !std::isfinite(n) || n<0 || n>((color || key=="alpha") ? 1 : 10))
                throw Error("Particle parameter out of range: "+key);
        }
        auto wrapped=values.value(key).toObject();
        if ((values.value(key).isObject() && !wrapped.contains("value")) || values.value(key).isArray())
            throw Error("Unknown particle binding");
        if (wrapped.isEmpty()) values.insert(key,it.value());
        else { wrapped.insert("value",it.value()); values.insert(key,wrapped); }
    }
    doc.editComponent(id,"instanceoverride",values);
}

bool followsCursor(const QJsonObject &layer)
{
    return layer.value("origin").toObject().value("script")==cursorScript;
}

void followCursor(Document &doc, qint64 id, bool enabled)
{
    const auto layer=doc.get(id,"").toObject();
    if (followsCursor(layer)==enabled) return;
    const auto origin=layer.value("origin");
    if (layer.contains("parent") || (enabled && !origin.isString()))
        throw Error("Choose a root layer with an unbound position");
    if (enabled) doc.editComponent(id,"origin",QJsonObject{{"value",origin},{"script",cursorScript}});
    else {
        const auto obj=origin.toObject();
        if (obj.size()!=2 || !obj.value("value").isString()) throw Error("Position has other bindings");
        doc.editComponent(id,"origin",obj.value("value"));
    }
}
} // namespace wpe::scene
