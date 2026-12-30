// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "effectprogram.h"
#include "effects.h"
#include "assets.h"
#include "authoring.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace wpe::scene::program {
namespace {
using pkg::Error;
using Obj=QJsonObject;
using Arr=QJsonArray;
using Files=QMap<QString,QByteArray>;

constexpr auto Vertex=R"(uniform mat4 g_ModelViewProjectionMatrix;
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
varying vec2 v_Uv;

void main()
{
    v_Uv = a_TexCoord;
    gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);
}
)";

constexpr auto Gain=R"(uniform sampler2D g_Texture0;
uniform float u_Gain; // {"material":"gain","default":1.0,"range":[0,2]}
varying vec2 v_Uv;

void main()
{
    vec4 pixel = texSample2D(g_Texture0, v_Uv);
    gl_FragColor = vec4(pixel.rgb * u_Gain, pixel.a);
}
)";

constexpr auto Negative=R"(uniform sampler2D g_Texture0;
varying vec2 v_Uv;

void main()
{
    vec4 pixel = texSample2D(g_Texture0, v_Uv);
    gl_FragColor = vec4(vec3(1.0, 1.0, 1.0) - pixel.rgb, pixel.a);
}
)";

constexpr auto Mix=R"(uniform sampler2D g_Texture0;
uniform sampler2D g_Texture1;
uniform float u_Ratio; // {"material":"ratio","default":0.5,"range":[0,1]}
varying vec2 v_Uv;

void main()
{
    vec4 a = texSample2D(g_Texture0, v_Uv);
    vec4 b = texSample2D(g_Texture1, v_Uv);
    gl_FragColor = a * (1.0 - u_Ratio) + b * u_Ratio;
}
)";

void require(bool valid,const QString &message)
{
    if (!valid) throw Error(message);
}

void keys(const Obj &obj,const QStringList &allowed)
{
    for (auto it=obj.begin();it!=obj.end();++it)
        require(allowed.contains(it.key()),"Unknown program field: "+it.key());
}

QByteArray pack(const Obj &value)
{
    return QJsonDocument(value).toJson(QJsonDocument::Compact);
}

QString digest(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

struct Contract {
    QMap<QString,QString> fields;
};

// Validate the subset used by authorable passes, without resolving includes
// or interpreting comments as executable shader tokens.
QMap<QString,QString> shader(const QString &src,const QString &where,bool fragment,
                            int count,Contract &contract)
{
    auto ensure=[&](bool valid,const QString &msg){require(valid,where+": "+msg);};
    ensure(!src.trimmed().isEmpty() && src.toUtf8().size()<=65536 && !src.contains(QChar::Null) &&
           src.isValidUtf16(),"expected 1..65536 UTF-8 bytes");
    static const QRegularExpression comments(R"(/\*[\s\S]*?\*/|//[^\r\n]*)");
    QString clean=src;
    clean.replace(comments," ");
    ensure(!clean.contains("/*") && !clean.contains("*/"),"unclosed comment");
    ensure(!clean.contains('#') && !clean.contains('\\'),"external includes and directives are not supported");
    // On Windows the player translates to HLSL. Numeric constructors such
    // as vec3(1.0) otherwise produce X3014 and a red error surface.
    static const QRegularExpression scalarCtor(
        R"(\bvec([234])\s*\(\s*[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?[fF]?\s*\))");
    const auto scalar=scalarCtor.match(clean);
    ensure(!scalar.hasMatch(),"use CAST"+scalar.captured(1)+" or supply every vector component");
    QString parens;
    const QString open="([{",close=")]}";
    for (const auto ch : std::as_const(clean)) {
        if (open.contains(ch)) {
            ensure(parens.size()<128,"too deeply nested");
            parens+=ch;
        } else if (close.contains(ch)) {
            ensure(!parens.isEmpty() && open.indexOf(parens.back())==close.indexOf(ch),"unbalanced brackets");
            parens.chop(1);
        }
    }
    ensure(parens.isEmpty(),"unbalanced brackets");
    static const QRegularExpression entry(R"(\bvoid\s+main\s*\(\s*(?:void\s*)?\)\s*\{)");
    auto entries=entry.globalMatch(clean);
    ensure(entries.hasNext(),"missing void main()");
    entries.next();
    ensure(!entries.hasNext(),"multiple entry points");
    const auto output=fragment ? "gl_FragColor" : "gl_Position";
    ensure(QRegularExpression(QStringLiteral(R"(\b%1\s*=(?!=))").arg(output)).match(clean).hasMatch(),
           QStringLiteral("missing output ")+output);
    static const QRegularExpression sampler(R"(\buniform\s+sampler2D\s+g_Texture([0-3])\s*;)");
    static const QRegularExpression samplerType(R"(\bsampler\w*\b)");
    static const QRegularExpression referenced(R"(\bg_Texture([0-9]+)\b)");
    QSet<int> seen;
    auto declarations=sampler.globalMatch(clean);
    while (declarations.hasNext()) {
        int n=declarations.next().captured(1).toInt();
        ensure(fragment && n<count && !seen.contains(n),"unknown or duplicate texture slot");
        seen.insert(n);
    }
    ensure(clean.count(samplerType)==seen.size() && seen.size()==(fragment ? count : 0),
           "declare one sampler2D g_TextureN per input in the fragment shader");
    auto uses=referenced.globalMatch(clean);
    while (uses.hasNext()) {
        const auto slot=uses.next().captured(1);
        ensure(slot.size()==1 && seen.contains(slot.toInt()),"undeclared texture slot");
    }
    QMap<QString,QString> vars;
    static const QRegularExpression varying(R"(\bvarying\s+(\w+)\s+(\w+)\s*;)");
    auto varyings=varying.globalMatch(clean);
    while (varyings.hasNext()) {
        const auto m=varyings.next();
        ensure(!vars.contains(m.captured(2)),"duplicate varying");
        vars.insert(m.captured(2),m.captured(1));
    }
    static const QRegularExpression annotations(
        R"(^uniform\s+(float|vec[234]|sampler2D)\s+\w+\s*;\s*//\s*(\{.*\})$)");
    for (const auto &line : src.split('\n')) {
        const auto m=annotations.match(line.trimmed());
        if (!m.hasMatch()) continue;
        const auto data=QJsonDocument::fromJson(m.captured(2).toUtf8());
        ensure(data.isObject(),"malformed material annotation");
        const auto meta=data.object();
        // Texture slots of a custom graph have one owner. A second writer in
        // the instance (e.g. an implicit mask) would silently shadow an edge.
        ensure(m.captured(1)!="sampler2D","connect samplers in the input list");
        const auto prop=meta.value("material").toString();
        if (!prop.isEmpty()) {
            ensure(!contract.fields.contains(prop) || contract.fields.value(prop)==m.captured(1),
                   "incompatible parameter "+prop);
            contract.fields.insert(prop,m.captured(1));
        }
    }
    return vars;
}

struct Bundle {
    Files files;
    QString file;
    Obj graph;
    QMap<QString,Contract> contracts;
};

Bundle compile(const Obj &program,const Arr &textures)
{
    keys(program,{"name","passes"});
    const auto name=program.value("name").toString();
    static const QRegularExpression badText(R"([\x00-\x1f\x7f])");
    require(!name.trimmed().isEmpty() && name==name.trimmed() && name.size()<=96 &&
            name.isValidUtf16() && !badText.match(name).hasMatch(),"Expected an effect name (1..96 characters)");
    const auto passes=program.value("passes").toArray();
    require(!passes.isEmpty() && passes.size()<=8,"Expected 1..8 effect passes");
    const auto recipe=pack(program);
    require(recipe.size()<=512*1024,"Effect source exceeds 512 KiB");
    const auto stem="effects/wpe_"+digest(recipe).left(24);
    Bundle out;
    out.file=stem+"/effect.json";
    out.files.insert(stem+"/source.json",recipe);
    Arr stages,buffers,deps,project;
    QMap<QString,QString> made;
    QString prior="previous";
    static const QRegularExpression identifier(R"(\A[a-z][a-z0-9_]{0,23}\z)");
    for (int n=0;n<passes.size();++n) {
        const auto pass=passes.at(n).toObject();
        const auto key=pass.value("key").toString();
        const auto label=QString("Pass %1 (%2)").arg(n+1).arg(key);
        keys(pass,{"key","scale","inputs","vertex","fragment"});
        require(identifier.match(key).hasMatch() && key!="source" && key!="last" && key!="previous" &&
                !made.contains(key),label+": invalid or duplicate pass key");
        int scale=pass.value("scale").toInt();
        require(scale==1 || scale==2 || scale==4 || scale==8,label+": scale must be 1, 2, 4 or 8");
        const bool final=n==passes.size()-1;
        require(!final || scale==1,label+": final output must be full resolution");
        const auto inputs=pass.value("inputs").toArray();
        require(!inputs.isEmpty() && inputs.size()<=4,label+": expected 1..4 inputs");
        const auto custom=pass.value("vertex").toString(),frag=pass.value("fragment").toString();
        const auto vert=custom=="auto" ? vertex(final) : custom;
        auto &contract=out.contracts[key];
        const auto outputs=shader(vert,label+".vert",false,inputs.size(),contract);
        const auto varyings=shader(frag,label+".frag",true,inputs.size(),contract);
        for (auto it=varyings.begin();it!=varyings.end();++it)
            require(outputs.value(it.key())==it.value(),label+": varying mismatch: "+it.key());

        const auto shaderName=stem+"_"+key;
        const auto matFile="materials/"+shaderName+".json";
        const auto target="_rt_WPE"+stem.right(12)+"_"+QString::number(n+1);
        Obj material{{"blending","normal"},{"cullmode","nocull"},{"depthtest","disabled"},
                     {"depthwrite","disabled"},{"shader",shaderName}};
        Obj stage{{"material",matFile}};
        Arr bindings,tex;
        for (int i=0;i<inputs.size();++i) {
            const auto source=inputs.at(i).toString();
            if (source.startsWith("tex:")) {
                const auto file=source.mid(4);
                require(i>0 && textures.contains(file),label+": select an available project TEX on a secondary slot");
                while (tex.size()<i) tex.append(QJsonValue::Null);
                tex.append(file.mid(10,file.size()-14));
                if (!project.contains(file)) project.append(file);
                continue;
            }
            const auto origin=source=="source" ? QString("previous") : source=="last" ? prior : made.value(source);
            require(!origin.isEmpty(),label+": input must reference an earlier pass: "+source);
            bindings.append(Obj{{"name",origin},{"index",i}});
        }
        stage.insert("bind",bindings);
        if (!tex.isEmpty()) material.insert("textures",tex);
        if (!final) {
            stage.insert("target",target);
            buffers.append(Obj{{"name",target},{"scale",scale},{"format","rgba_backbuffer"}});
        }
        prior=target;
        made.insert(key,target);
        stages.append(stage);
        const auto vertexFile="shaders/"+shaderName+".vert";
        const auto fragmentFile="shaders/"+shaderName+".frag";
        out.files.insert(matFile,pack({{"passes",Arr{material}}}));
        out.files.insert(vertexFile,vert.toUtf8());
        out.files.insert(fragmentFile,frag.toUtf8());
        deps.append(matFile);
        deps.append(vertexFile);
        deps.append(fragmentFile);
    }
    for (const auto &file : std::as_const(project)) deps.append(file);
    Obj spec{{"name",name},{"description",name},{"version",1},{"group","colorize"},
             {"passes",stages},{"dependencies",deps}};
    if (!buffers.isEmpty()) spec.insert("fbos",buffers);
    const auto routes=effectRoutes(spec,false);
    out.files.insert(out.file,pack(spec));
    out.graph={{"name",name},{"file",out.file},{"routes",routes},{"fbos",buffers},{"textures",project},
               {"files",out.files.size()},{"compiledByPlayer",false}};
    return out;
}

Arr projectTextures(const Document &doc)
{
    Arr result;
    for (const auto &e : doc.assets().entries())
        if (e.path.startsWith("materials/") && e.path.endsWith(".tex") &&
            e.path.size()>14 && e.size>=48 && !e.path.startsWith("materials/_rt_"))
            result.append(e.path);
    return result;
}

Arr effects(const Document &doc,qint64 id)
{
    const auto layer=doc.get(id,"").toObject();
    auto value=[&](const QString &key){
        auto v=layer.value(key);
        return v.isObject() ? v.toObject().value("value") : v;
    };
    require(!value("image").toString().isEmpty() || value("text").isString(),"Select an image or text layer");
    require(!layer.contains("effects") || layer.value("effects").isArray(),"Invalid effect stack");
    return layer.value("effects").toArray();
}

bool managed(const QString &file)
{
    static const QRegularExpression pattern(R"(\Aeffects/wpe_[0-9a-f]{24}/effect\.json\z)");
    return pattern.match(file).hasMatch();
}

void verifyTextures(const Document &doc,const Bundle &bundle)
{
    for (const auto &ref : bundle.graph.value("textures").toArray()) {
        const auto path=ref.toString();
        const auto prefix=doc.assets().readRange(path,0,18);
        require(prefix.startsWith("TEXV") && prefix.mid(9,4)=="TEXI","Invalid project texture: "+path);
    }
}

// Compare everything, including the original source. An editor from another
// version could have legitimately changed any one of these files.
Files additions(const Document &doc,const Bundle &bundle)
{
    auto files=bundle.files;
    for (const auto &entry : doc.assets().entries()) {
        auto it=files.find(entry.path.normalized(QString::NormalizationForm_C).toCaseFolded());
        if (it==files.end()) continue;
        require(entry.path==it.key() && entry.size==it.value().size() &&
                doc.assets().readEntry(entry.path,it.value().size())==it.value(),
                "Effect dependency conflicts with an existing project file: "+entry.path);
        files.erase(it);
    }
    return files;
}

struct Existing {
    Obj recipe;
    QMap<QString,Obj> overrides;
    QMap<QString,Contract> contracts;
    QString expected;
};

Existing read(const Document &doc,const Arr &stack,int index,const Arr &textures)
{
    const auto instance=stack.at(index).toObject();
    const auto file=instance.value("file").toString();
    require(managed(file),"Select a WPE custom effect");
    const auto name=file.section('/',0,1)+"/source.json";
    auto recipe=json::object(doc.assets().readEntry(name,512*1024),name);
    auto bundle=compile(recipe,textures);
    require(file==bundle.file && additions(doc,bundle).isEmpty(),"Modified or incomplete custom effect");
    verifyTextures(doc,bundle);
    const auto old=instance.value("passes").toArray();
    const auto passes=recipe.value("passes").toArray();
    require(old.size()==passes.size(),"Pass count mismatch");
    QMap<QString,Obj> overrides;
    for (int i=0;i<old.size();++i) {
        const auto state=old.at(i).toObject();
        require(state.value("id").toInteger(-1)>=0,"Invalid pass instance");
        overrides.insert(passes.at(i).toObject().value("key").toString(),state);
    }
    return {recipe,overrides,bundle.contracts,digest(pack({{"index",index},{"instance",instance}}))};
}

void protect(const Existing &existing,const Bundle &next)
{
    for (auto it=existing.overrides.begin();it!=existing.overrides.end();++it) {
        const auto key=it.key();
        const auto state=it.value();
        const auto before=existing.contracts.value(key);
        const auto after=next.contracts.value(key);
        if (!next.contracts.contains(key)) {
            // Explicit removal is allowed for ordinary numeric overrides, but
            // never drop a user property, script, texture or unknown field.
            keys(state,{"id","constantshadervalues"});
            require(!state.contains("constantshadervalues") || state.value("constantshadervalues").isObject(),
                    "Unknown parameter structure: "+key);
            for (const auto &v : state.value("constantshadervalues").toObject())
                require(v.isString() || v.isDouble(),"Pass has bound parameters: "+key);
            continue;
        }
        // A shader edit cannot orphan a parameter that the user already set.
        const auto fields=state.value("constantshadervalues").toObject();
        for (auto v=fields.begin();v!=fields.end();++v)
            require(before.fields.value(v.key())==after.fields.value(v.key()),
                    "Preserve the type and name of the edited parameter: "+key+" / "+v.key());
    }
}
} // namespace

QString vertex(bool finalPass)
{
    // Off-screen passes receive clip-space coordinates. The final pass alone
    // projects the geometry of the layer into the scene.
    if (finalPass) return QString::fromLatin1(Vertex);
    return QStringLiteral(R"(attribute vec3 a_Position;
attribute vec2 a_TexCoord;
varying vec2 v_Uv;

void main()
{
    v_Uv = a_TexCoord;
    gl_Position = vec4(a_Position, 1.0);
}
)");
}

Obj stage(const QString &preset,const QString &key)
{
    require(preset=="gain" || preset=="negative" || preset=="mix","Unknown shader preset");
    const auto fragment=preset=="gain" ? Gain : preset=="negative" ? Negative : Mix;
    return {{"key",key},{"inputs",preset=="mix" ? Arr{"last","source"} : Arr{"last"}},
            {"scale",1},{"vertex","auto"},{"fragment",QString::fromLatin1(fragment)}};
}

Obj inspect(const Document &doc,qint64 id,int index)
{
    const auto stack=effects(doc,id);
    const auto textures=projectTextures(doc);
    Arr choices;
    for (int i=0;i<stack.size();++i) {
        const auto fx=stack.at(i).toObject();
        if (managed(fx.value("file").toString()))
            choices.append(Obj{{"index",i},{"name",fx.value("name")},{"id",fx.value("id")}});
    }
    Obj info{{"id",id},{"editable",choices},{"textures",textures},{"locked",doc.locked(id)}};
    info.insert("outputVertex",vertex(true));
    info.insert("intermediateVertex",vertex(false));
    if (index==-1) {
        info.insert("program",Obj{{"name","Custom"},{"passes",Arr{stage("gain","p1")}}});
        info.insert("presets",Obj{{"gain",stage("gain","gain")},{"negative",stage("negative","negative")},
                                  {"mix",stage("mix","mix")}});
    } else {
        require(index>=0 && index<stack.size(),"Invalid effect index");
        const auto old=read(doc,stack,index,textures);
        info.insert("index",index);
        info.insert("expected",old.expected);
        info.insert("program",old.recipe);
        info.insert("overrides",stack.at(index).toObject().value("passes"));
    }
    return info;
}

Obj check(const Obj &program,const Arr &textures,const Obj &existing)
{
    const auto next=compile(program,textures);
    if (existing.contains("index")) {
        Existing old;
        old.recipe=existing.value("program").toObject();
        old.contracts=compile(old.recipe,textures).contracts;
        auto passes=old.recipe.value("passes").toArray();
        const auto states=existing.value("overrides").toArray();
        require(passes.size()==states.size(),"Unexpected number of overrides");
        for (int i=0;i<passes.size();++i)
            old.overrides.insert(passes.at(i).toObject().value("key").toString(),states.at(i).toObject());
        protect(old,next);
    }
    return next.graph;
}

Obj build(Document &doc,qint64 id,const Obj &program,int index,const QString &expected,bool validateOnly)
{
    require(!doc.locked(id),"Layer is locked");
    auto stack=effects(doc,id);
    require(index>=-1 && index<stack.size(),"Invalid effect index");
    const auto textures=projectTextures(doc);
    const bool edit=index>=0;
    Existing old;
    if (edit) {
        old=read(doc,stack,index,textures);
        require(expected==old.expected,"Stale or missing effect revision. Reopen the effect first");
    } else require(expected.isEmpty(),"Expected an index for this revision");

    const auto compiled=compile(program,textures);
    verifyTextures(doc,compiled);
    protect(old,compiled);
    const auto files=additions(doc,compiled);
    if (!files.isEmpty()) {
        const auto links=AssetCatalog(doc).list().value("links").toArray();
        for (const auto &ref : links) {
            const auto path=ref.toObject().value("path").toString().normalized(QString::NormalizationForm_C).toCaseFolded();
            require(!files.contains(path),"New files conflict with unresolved references: "+path);
        }
    }
    auto next=nextObjectId(doc);
    Obj instance=edit ? stack.at(index).toObject() : Obj{{"id",next++},{"visible",true}};
    Arr states;
    for (const auto &v : program.value("passes").toArray()) {
        const auto key=v.toObject().value("key").toString();
        if (old.overrides.contains(key)) states.append(old.overrides.value(key));
        else states.append(Obj{{"id",next++}});
    }
    instance.insert("passes",states);
    instance.insert("file",compiled.file);
    instance.insert("name",program.value("name"));
    const auto revision=doc.revision();
    const int slot=edit ? index : stack.size();
    if (!validateOnly) {
        if (edit) {
            stack.replace(index,instance);
            doc.editComponent(id,"effects",stack,files);
        } else doc.appendEffect(id,instance,files);
    }
    auto result=compiled.graph;
    result.insert("id",id);
    result.insert("index",slot);
    result.insert("effectId",instance.value("id"));
    result.insert("validateOnly",validateOnly);
    result.insert("changed",revision!=doc.revision());
    result.insert("newFiles",files.size());
    if (!validateOnly)
        result.insert("expected",digest(pack({{"index",slot},{"instance",instance}})));
    return result;
}
} // namespace wpe::scene::program
