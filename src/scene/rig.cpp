// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigbuild.h"
#include "assets.h"
#include "authoring.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QtMath>

namespace wpe::scene::rig {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using pkg::Error;
using Files=QMap<QString,QByteArray>;

void ensure(bool condition,const QString &message)
{
    if (!condition) throw Error(message);
}

QString plain(const QJsonValue &value)
{
    return value.isObject() ? value.toObject().value("value").toString() : value.toString();
}

QString hash(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

Arr point(QVector3D v)
{
    return {v.x(),v.y(),v.z()};
}

Obj skeleton(const Model &m,int i,const Pose &pose)
{
    const auto &b=m.bones.at(i);
    const auto base=m.bind(i);
    Arr matrix;
    for (int k=0;k<16;++k) matrix.append(base.constData()[k]);
    return {{"index",i},{"parent",b.parent},{"name",b.name},{"type",int(b.type)},
            {"simulation",b.simulation},{"bind",matrix},{"joint",point(pose.joints.at(i).map(QVector3D()))}};
}

void verifyInstances(const Model &m,const Arr &instances)
{
    ensure(instances.size()<=4096,"Too many animation layers");
    QSet<qint64> seen;
    for (const auto &value : instances) {
        const auto a=value.toObject();
        const auto id=a.value("id").toInteger(-1);
        ensure(id>=0 && !seen.contains(id),"Invalid or duplicate animation layer ID");
        seen.insert(id);
        m.clip(a.value("animation").toInt(-1));
    }
}
} // namespace

Draft Draft::open(Document &doc,qint64 id,const QString &root)
{
    Draft out;
    out.id=id;
    out.nextId=availableObjectId(doc).value_or(-1);
    out.locked=doc.locked(id);
    const auto layer=doc.get(id,"").toObject();
    out.image=plain(layer.value("image"));
    ensure(out.image.startsWith("models/") && out.image.endsWith(".json",Qt::CaseInsensitive),
           "Choose an image layer with a puppet model");
    AssetCatalog library(doc,root);
    QHash<QString,QString> paths;
    for (const auto &e : doc.assets().entries()) paths.insert(e.path.toCaseFolded(),e.path);
    const auto read=[&](const QString &name,int max) {
        const auto path=paths.value(name.toCaseFolded());
        if (!path.isEmpty()) return doc.assets().readEntry(path,max);
        out.external=true;
        return library.supplement(name,max);
    };
    out.descriptor=read(out.image,2*1024*1024);
    const auto descriptor=json::object(out.descriptor,out.image);
    out.file=plain(descriptor.value("puppet"));
    ensure(out.file.startsWith("models/") && out.file.endsWith(".mdl",Qt::CaseInsensitive),
           "This image has no editable puppet MDL");
    out.model=Model::read(read(out.file,Model::MaxBytes));
    ensure(out.model.material.startsWith("materials/") && out.model.material.endsWith(".json",Qt::CaseInsensitive) &&
           out.model.material==plain(descriptor.value("material")),"Puppet material differs from the image descriptor");
    const auto instances=layer.value("animationlayers");
    ensure(instances.isUndefined() || instances.isArray(),"Unsupported animation instance layout");
    out.instances=instances.toArray();
    verifyInstances(out.model,out.instances);
    out.expected=hash(QJsonDocument(Obj{{"id",id},{"image",layer.value("image")},{"instances",out.instances},
        {"model",hash(out.descriptor)},{"bytes",hash(out.model.bytes)}}).toJson(QJsonDocument::Compact));
    return out;
}

Obj Draft::info(bool detailed) const
{
    Obj result{{"id",id},{"image",image},{"file",file},{"locked",locked},{"external",external},
               {"version",model.version},{"material",model.material},{"vertices",model.count},
               {"triangles",model.indices.size()/3},{"boneCount",model.bones.size()},
               {"clipCount",model.clips.size()},{"instanceCount",instances.size()},{"signature",expected}};
    if (!detailed) return result;
    result.insert("sha256",hash(model.bytes));
    result.insert("parts",model.parts);
    result.insert("secondaryUv",model.secondUv);
    result.insert("sections",Arr::fromStringList(model.sections));
    result.insert("masks",Arr::fromStringList(model.masks));
    result.insert("attachments",model.attachments);
    result.insert("instances",instances);
    Arr clips;
    for (const auto &a : model.clips)
        clips.append(Obj{{"id",a.id},{"name",a.name},{"fps",model.fps(a)},{"mode",a.mode},
                         {"lastFrame",a.length},{"tracks",a.tracks.size()},{"events",a.events},
                         {"blendCurves",a.blendCurves},{"scalarCurves",a.scalarCurves}});
    result.insert("clips",clips);
    result.insert("bones",pose().value("bones"));
    return result;
}

Obj Draft::pose(int clipId,int frame) const
{
    const auto p=model.pose(clipId,frame);
    Arr joints;
    const auto *a=clipId<0 ? nullptr : &model.clip(clipId);
    for (int i=0;i<model.bones.size();++i) {
        auto item=skeleton(model,i,p);
        if (a) {
            auto data=model.sample(*a,i,frame);
            item.insert("translation",Arr{data[0],data[1],data[2]});
            item.insert("angles",Arr{qRadiansToDegrees(data[3]),qRadiansToDegrees(data[4]),qRadiansToDegrees(data[5])});
            item.insert("scale",Arr{data[6],data[7],data[8]});
        }
        joints.append(item);
    }
    return {{"id",id},{"clip",clipId},{"frame",frame},{"bones",joints},
            {"reference","single-clip local pose, no runtime blending, scripts or physics"}};
}

Obj Draft::mesh(int start,int limit,int triangles,int clipId,int frame) const
{
    ensure(limit>=1 && limit<=2048 && start>=0 && start<=model.count &&
           triangles>=0 && triangles<=model.indices.size()/3,"Invalid mesh page");
    const auto p=model.pose(clipId,frame);
    Arr vertices,faces;
    const int stop=qMin(start+limit,model.count);
    const int last=qMin(triangles+limit,int(model.indices.size()/3));
    for (int i=start;i<stop;++i) {
        const auto v=model.vertex(i);
        Arr bones,weights;
        if (!model.bones.isEmpty()) {
            for (int j=0;j<4;++j) {
                bones.append(v.bones[j]);
                weights.append(v.weights[j]);
            }
        }
        vertices.append(Obj{{"index",i},{"position",point(v.point)},{"uv",Arr{v.uv.x(),v.uv.y()}},
                            {"bones",bones},{"weights",weights},
                            {"deformed",point(clipId<0 ? v.point : p.deform(v))}});
    }
    for (int i=triangles;i<last;++i)
        faces.append(Arr{model.indices.at(i*3),model.indices.at(i*3+1),model.indices.at(i*3+2)});
    return {{"id",id},{"clip",clipId},{"frame",frame},{"vertexCount",model.count},
            {"triangleCount",model.indices.size()/3},{"vertices",vertices},{"triangles",faces},
            {"nextVertex",stop},{"nextTriangle",last},{"reference","model space, single-clip linear skinning"}};
}

Obj list(Document &doc,const QString &root)
{
    const auto links=AssetCatalog(doc,root).list().value("links").toArray();
    QMap<QString,QString> models;
    for (const auto &value : links) {
        const auto link=value.toObject();
        if (link.value("kind")=="puppet") models.insert(link.value("from").toString(),link.value("path").toString());
    }
    Arr layers,issues;
    QHash<QString,Obj> cache;
    for (const auto &value : doc.get({},"/objects").toArray()) {
        const auto layer=value.toObject();
        const auto image=plain(layer.value("image"));
        if (!models.contains(image)) continue;
        const auto id=layer.value("id").toInteger();
        try {
            const auto key=image+QChar::Null+QString::fromUtf8(QJsonDocument(layer.value("animationlayers").toArray())
                                                             .toJson(QJsonDocument::Compact));
            if (!cache.contains(key) || (layer.contains("animationlayers") && !layer.value("animationlayers").isArray()))
                cache.insert(key,Draft::open(doc,id,root).info(false));
            auto summary=cache.value(key);
            summary.remove("signature");
            summary.insert("id",id);
            summary.insert("locked",doc.locked(id));
            layers.append(summary);
        } catch (const Error &e) {
            issues.append(Obj{{"id",id},{"image",image},{"file",models.value(image)},
                              {"message",QString::fromUtf8(e.what())}});
        }
    }
    return {{"layers",layers},{"issues",issues}};
}

namespace {
QByteArray pointTo(const QByteArray &descriptor,const QString &path)
{
    const auto model=json::object(descriptor,"puppet descriptor");
    QStringList key{"puppet"};
    if (model.value("puppet").isObject()) key.append("value");
    const auto patch=model.contains("puppet") ? json::replacement(descriptor,key,path)
                                              : json::insertMembers(descriptor,{},{{"puppet",path}});
    auto copy=descriptor;
    copy.replace(patch.offset,patch.before.size(),patch.after);
    ensure(plain(json::object(copy,"puppet descriptor").value("puppet"))==path,"Ambiguous puppet reference");
    return copy;
}

void uniqueFiles(Document &doc,Files &next)
{
    for (const auto &e : doc.assets().entries()) {
        const QString key=e.path.normalized(QString::NormalizationForm_C).toCaseFolded();
        if (!next.contains(key)) continue;
        const auto &data=next.constFind(key).value();
        ensure(e.path==key && e.size==data.size() && doc.assets().readEntry(key,data.size())==data,
               "Conflicting puppet resource: "+key);
        next.remove(key);
    }
    if (next.isEmpty()) return;
    const auto references=AssetCatalog(doc).list().value("links").toArray();
    for (const auto &v : references) {
        const auto path=v.toObject().value("path").toString();
        ensure(!next.contains(path.normalized(QString::NormalizationForm_C).toCaseFolded()),
               "New puppet resources would change an existing reference: "+path);
    }
}

Obj saveDraft(Document &doc,Draft &draft,bool geometryChanged,bool changed,bool validateOnly)
{
    const auto id=draft.id;
    verifyInstances(draft.model,draft.instances);
    Files files;
    if (geometryChanged) {
        // Re-parse the exact bytes going to disk, before changing the archive.
        const auto checked=Model::read(draft.model.bytes);
        verifyInstances(checked,draft.instances);
        draft.file="models/wpe_rigs/"+hash(checked.bytes).left(32)+".mdl";
        draft.descriptor=pointTo(draft.descriptor,draft.file);
        draft.image="models/wpe_rigs/"+hash(draft.descriptor).left(32)+".json";
        files.insert(draft.file,checked.bytes);
        files.insert(draft.image,draft.descriptor);
        uniqueFiles(doc,files);
    }
    if (!validateOnly && changed)
        doc.commitRig(id,draft.image,draft.instances,files);
    return {{"id",id},{"changed",changed && !validateOnly},{"wouldChange",changed},{"validateOnly",validateOnly},
            {"image",draft.image},{"file",draft.file},{"newFiles",files.size()},{"sha256",hash(draft.model.bytes)},
            {"instances",draft.instances}};
}
} // namespace

bool referencesMesh(Document &doc,const QString &image)
{
    for (const auto &e : doc.assets().entries())
        if (e.path.compare(image,Qt::CaseInsensitive)==0)
            return json::object(doc.assets().readEntry(e.path,2*1024*1024),e.path).contains("puppet");
    return image.startsWith("models/wpe_rigs/",Qt::CaseInsensitive);
}

Obj retexture(Document &doc,qint64 id,const QImage &image)
{
    ensure(!doc.locked(id),"图层已锁定，请先解锁。");
    auto draft=Draft::open(doc,id);
    QString original;
    for (const auto &entry : doc.assets().entries())
        if (entry.path.compare(draft.model.material,Qt::CaseInsensitive)==0) original=entry.path;
    ensure(!original.isEmpty(),"请先将网格使用的材质放入工程。");
    auto material=doc.assets().readEntry(original,2*1024*1024);
    const auto passes=json::object(material,original).value("passes").toArray();
    ensure(passes.size()==1,"骨骼换图需要单一的图片材质通道。");
    const auto pass=passes.first().toObject();
    const auto shader=plain(pass.value("shader"));
    const auto textures=pass.value("textures").toArray();
    ensure((shader=="genericimage4" || shader=="genericimage3" || shader=="genericimage2") &&
           textures.size()==1 && !plain(textures.first()).isEmpty(),"骨骼换图需要原生普通图片材质。");
    const auto paths=visualPaths(doc,"wpe_rigs/base_",id);
    auto revise=[](QByteArray &bytes,QStringList path,const QJsonValue &field,const QString &value) {
        if (field.isObject()) path.append("value");
        const auto patch=json::replacement(bytes,path,value);
        bytes.replace(patch.offset,patch.before.size(),patch.after);
        ensure(json::at(json::object(bytes,"rig texture"),path)==value,"Ambiguous puppet material override");
    };
    revise(material,{"passes","0","textures","0"},textures.first(),paths.stem);
    auto desc=draft.descriptor;
    revise(desc,{"material"},json::object(desc,draft.image).value("material"),paths.material);
    draft.model.setMaterial(paths.material);
    const auto binary="models/wpe_rigs/"+hash(draft.model.bytes).left(32)+".mdl";
    desc=pointTo(desc,binary);
    const auto model="models/wpe_rigs/"+hash(desc).left(32)+".json";
    Files files{{paths.texture,maskTexture(image)},{paths.material,material},
                {binary,draft.model.bytes},{model,desc}};
    uniqueFiles(doc,files);
    const int w=image.width(),h=image.height();
    // The player keeps the mesh in its bind coordinates even for a smaller
    // replacement. Keep the editor's box and any authored size binding too.
    doc.design(id,{{"image",model}},files);
    return {{"id",id},{"texture",paths.texture},{"material",paths.material},{"model",model},
            {"width",w},{"height",h},{"puppet",binary},{"preservedRig",true}};
}

Obj edit(Document &doc,qint64 id,const QString &root,const Arr &steps,const QString &expected,bool validateOnly)
{
    auto draft=Draft::open(doc,id,root);
    ensure(expected.isEmpty() || draft.expected==expected,"Puppet changed. Read the current rig first");
    ensure(!draft.locked,"Layer is locked");
    const auto source=draft.model.bytes;
    const auto playback=draft.instances;
    draft.apply(steps);
    return saveDraft(doc,draft,source!=draft.model.bytes,source!=draft.model.bytes || playback!=draft.instances,validateOnly);
}

Obj create(Document &doc,qint64 id,const Obj &recipe,const Arr &steps,const QString &expected,bool validateOnly)
{
    ensure(!doc.locked(id),"图层已锁定，请先解锁。");
    const auto source=Source::open(doc,id);
    ensure(expected.isEmpty() || source.signature==expected,"图片或场景编号已更改，请重新读取图层。");
    auto draft=source.build(recipe);
    if (!steps.isEmpty()) draft.apply(steps);
    auto result=saveDraft(doc,draft,true,true,validateOnly);
    result.insert("source",source.info());
    result.insert("vertices",draft.model.count);
    result.insert("triangles",draft.model.indices.size()/3);
    result.insert("bones",draft.model.bones.size());
    result.insert("motions",draft.model.clips.size());
    return result;
}
} // namespace wpe::scene::rig

namespace wpe::scene {
void Document::commitRig(qint64 id,const QString &image,const QJsonArray &instances,
                         const QMap<QString,QByteArray> &files)
{
    if (locked(id)) throw pkg::Error("Layer is locked");
    const int i=order(id);
    auto expected=layer(i);
    const QStringList base{"objects",QString::number(i)};
    QList<json::Patch> patches;
    auto field=expected.value("image");
    auto wrapper=field.toObject();
    if (field.isObject()) field=wrapper.value("value");
    if (!field.isString()) throw pkg::Error("Expected an image layer");
    if (image!=field.toString()) {
        auto path=base+QStringList{"image"};
        if (wrapper.isEmpty()) expected.insert("image",image);
        else {
            path.append("value");
            wrapper.insert("value",image);
            expected.insert("image",wrapper);
        }
        patches.append(json::replacement(m_raw,path,image));
    }
    const QString key="animationlayers";
    const auto before=expected.value(key).toArray();
    if (before!=instances) {
        const auto path=base+QStringList{key};
        bool sameOrder=before.size()==instances.size();
        for (int row=0;sameOrder && row<before.size();++row)
            sameOrder=before.at(row).toObject().value("id")==instances.at(row).toObject().value("id");
        if (sameOrder) {
            // Keep all other rows byte for byte, including unknown fields.
            for (int row=0;row<before.size();++row) {
                if (before.at(row)==instances.at(row)) continue;
                const auto old=before.at(row).toObject(), now=instances.at(row).toObject();
                const auto rowPath=path+QStringList{QString::number(row)};
                QJsonObject added;
                for (auto it=now.begin();it!=now.end();++it) {
                    const auto was=old.value(it.key());
                    if (was==it.value()) continue;
                    if (was.isUndefined()) added.insert(it.key(),it.value());
                    else if (was.isObject())
                        patches.append(json::replacement(m_raw,rowPath+QStringList{it.key(),"value"},
                                                       it.value().toObject().value("value")));
                    else patches.append(json::replacement(m_raw,rowPath+QStringList{it.key()},it.value()));
                }
                if (!added.isEmpty()) patches.append(json::insertMembers(m_raw,rowPath,added));
            }
        } else if (expected.contains(key)) patches.append(json::replacement(m_raw,path,instances));
        else patches.append(json::insertMembers(m_raw,base,{{key,instances}}));
        expected.insert(key,instances);
    }
    commit(base,expected,patches,"Edit puppet mesh and animation",files.isEmpty() ? nullptr : &files,true);
}
} // namespace wpe::scene
