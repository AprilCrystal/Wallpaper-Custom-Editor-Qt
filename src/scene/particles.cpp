// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "particles.h"
#include "assets.h"
#include "authoring.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QHash>
#include <utility>
#include <algorithm>
#include <cmath>

namespace wpe::scene::particles {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using pkg::Error;
using Files=QMap<QString,QByteArray>;
constexpr int Limit=1024*1024;
constexpr int Total=8*Limit;
constexpr int MaxNodes=512;
const QStringList lists{"emitter","initializer","operator","renderer"};
void ensure(bool ok,const QString &message) {if (!ok) throw Error(message);}
void allowed(const Obj &item,const QStringList &keys)
{
    for (auto i=item.begin();i!=item.end();++i)
        ensure(keys.contains(i.key()),"Unknown particle command field: "+i.key());
}

QString digest(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
}

QString address(const QString &node,int index)
{
    return node.isEmpty() ? QString::number(index) : node+"/"+QString::number(index);
}

bool particleFile(const QString &path)
{
    if (!path.startsWith("particles/") || !path.endsWith(".json",Qt::CaseInsensitive) || path.contains('\\') ||
        path.contains(':') || path.contains(QChar::Null) || path.size()>4096) return false;
    for (const auto &piece : path.split('/'))
        if (piece.isEmpty() || piece=="." || piece==".." || piece.endsWith(' ') || piece.endsWith('.')) return false;
    return true;
}

struct Graph {
    Document &doc;
    AssetCatalog library;
    QMap<QString,QString> paths;
    QHash<QString,quint32> sizes;
    Files bytes;
    QMap<QString,Obj> objects;
    int total=0;
    Arr nodes;
    Graph(Document &d,const QString &root) : doc(d),library(d,root)
    {
        for (const auto &e : d.assets().entries()) {
            paths.insert(e.path.toCaseFolded(),e.path);
            sizes.insert(e.path,e.size);
        }
    }

    void read(const QString &name,const QString &node,QSet<QString> parents)
    {
        ensure(particleFile(name),"Unsafe particle reference: "+name);
        ensure(nodes.size()<MaxNodes && parents.size()<12,"Particle hierarchy limit exceeded");
        const auto entry=paths.value(name.toCaseFolded());
        ensure(entry.isEmpty() || name==entry,"Ambiguous particle path casing: "+name);
        const auto key=name;
        ensure(!parents.contains(key),"Cyclic particle hierarchy: "+name);
        parents.insert(key);
        if (!objects.contains(key)) {
            const auto data=entry.isEmpty() ? library.supplement(key,Limit) : doc.assets().readEntry(key,Limit);
            const auto p=json::object(data,key);
            for (const auto &kind : QStringList{"children","controlpoint","emitter","initializer","operator","renderer"}) {
                const auto v=p.value(kind);
                if (v.isUndefined() || v.isNull()) continue;
                ensure(v.isArray() && v.toArray().size()<=1024,"Invalid particle section: "+kind);
                for (const auto &row : v.toArray())
                    ensure(row.isObject(),"Invalid particle row: "+kind);
            }
            bytes.insert(key,data);
            objects.insert(key,p);
        }
        total+=bytes.value(key).size();
        ensure(total<=Total,"Expanded particle data exceeds 8 MiB");
        const auto p=objects.value(key);
        nodes.append(Obj{{"node",node},{"file",key},{"source",entry.isEmpty() ? "engine" : "package"},
                         {"definition",p},{"hash",digest(bytes.value(key))}});
        const auto children=p.value("children").toArray();
        for (int i=0;i<children.size();++i)
            read(children.at(i).toObject().value("name").toString(),address(node,i),parents);
    }

    Obj load(qint64 id,const QString &root)
    {
        const auto layer=doc.get(id,"").toObject();
        const auto reference=layer.value("particle").toString();
        ensure(!reference.isEmpty(),"Select a particle layer");
        read(reference,{},{});
        const auto overrides=layer.value("instanceoverride");
        const auto presets=templates(root);
        Obj result{{"id",id},{"file",reference},{"locked",doc.locked(id)},{"nodes",nodes},
                   {"instance",overrides.toObject()},{"instanceEditable",overrides.isObject() || overrides.isNull() || overrides.isUndefined()},
                   {"templates",presets},{"changed",false},{"particleCheck",library.particleCheck(id)}};
        result.insert("signature",digest(QJsonDocument(result).toJson(QJsonDocument::Compact)));
        return result;
    }
};

void checkValue(const Obj &spec,const QJsonValue &value)
{
    const auto key=spec.value("key").toString(),kind=spec.value("kind").toString();
    const double lo=spec.value("min").toDouble(),hi=spec.value("max").toDouble();
    auto valid=[&](double n){ return std::isfinite(n) && n>=lo && n<=hi; };
    if (value.isString()) ensure(value.toString().size()<=160,"Particle vector too long");
    if (kind=="boolean") ensure(value.isBool(),"Expected boolean: "+key);
    else if (kind=="vec3" || kind=="vec2") {
        const auto items=value.toString().simplified().split(' ');
        ensure(items.size()==(kind=="vec2" ? 2 : 3),"Invalid vector: "+key);
        for (const auto &s : items) {
            bool ok=false;
            const auto n=s.toDouble(&ok);
            ensure(ok && valid(n),"Invalid vector component: "+key);
        }
    } else {
        const auto n=value.toDouble();
        ensure(value.isDouble() && valid(n) && (kind!="integer" || n==std::trunc(n)),
               QString("Expected %1 in %2..%3: %4").arg(kind).arg(lo).arg(hi).arg(key));
    }
}

void validatePairs(const Obj &row,const Obj &changes)
{
    auto pair=[&](const QString &a,const QString &b) {
        if (!changes.contains(a) && !changes.contains(b)) return;
        const auto x=row.value(a),y=row.value(b);
        if (x.isDouble() && y.isDouble())
            ensure(x.toDouble()<=y.toDouble(),a+" cannot exceed "+b);
    };
    for (const auto &stem : {"","distance","speed","frequency","scale","length","periodicdelay","periodicduration"}) {
        const QString key(stem);
        if (key.startsWith("periodic")) pair("min"+key,"max"+key);
        else pair(key+"min",key+"max");
    }
    if (changes.contains("audioprocessingfrequencystart") || changes.contains("audioprocessingfrequencyend")) {
        const auto start=row.value("audioprocessingfrequencystart").toInt(0);
        const auto end=row.value("audioprocessingfrequencyend").toInt(1);
        ensure(start<=end,"Audio start band cannot exceed end band");
    }
    if (changes.contains("audioprocessingbounds")) {
        const auto bounds=row.value("audioprocessingbounds").toString().simplified().split(' ');
        ensure(bounds.size()==2 && bounds[0].toDouble()<bounds[1].toDouble(),
               "Audio bounds must have a nonzero increasing range");
    }
    pair("starttime","endtime");
    pair("minlength","maxlength");
    pair("distanceinner","distanceouter");
    pair("blendinstart","blendinend");
    pair("blendoutstart","blendoutend");
}

Obj change(const QString &section,Obj row,const Obj &values)
{
    ensure(!values.isEmpty(),"Supply particle parameters");
    QMap<QString,Obj> fields;
    for (const auto &v : parameters(section,row))
        fields.insert(v.toObject().value("key").toString(),v.toObject());
    for (auto i=values.begin();i!=values.end();++i) {
        const auto key=i.key();
        ensure(fields.contains(key),"Unknown or read-only particle parameter: "+key);
        checkValue(fields.value(key),i.value());
        if (section=="controlpoint" && key=="pointer") {
            const auto flags=row.value("flags");
            ensure(flags.isUndefined() || flags.toInt(-1)>=0,"Unknown control point flags");
            const int old=flags.toInt();
            ensure((old&~1)==0 || !i.value().toBool() || (old&1),"Unsupported combination of control point flags");
            // Only replace the pointer bit. Preserve unrelated flags and the
            // legacy explicit boolean if the source contains one.
            if (row.contains("locktopointer")) {
                ensure(row.value("locktopointer").isBool(),"Unsupported pointer binding");
                row.insert("locktopointer",i.value());
            }
            row.insert("flags",i.value().toBool() ? old|1 : old&~1);
            continue;
        }
        const auto existing=row.value(key);
        if (section=="instance" && existing.isObject()) {
            auto binding=existing.toObject();
            ensure(binding.contains("value") && binding.value("value").type()==i.value().type(),"Unknown instance binding: "+key);
            binding.insert("value",i.value());
            row.insert(key,binding);
        } else {
            ensure(existing.isUndefined() || existing.isNull() || existing.type()==i.value().type(),
                   "Unsupported particle field format: "+key);
            row.insert(key,i.value());
        }
    }
    if (section!="instance") validatePairs(row,values);
    return row;
}

int nextRow(const Obj &p)
{
    QSet<int> taken;
    for (const auto &name : lists+QStringList{"children"})
        for (const auto &v : p.value(name).toArray()) taken.insert(v.toObject().value("id").toInt(-1));
    int n=1;
    while (taken.contains(n)) ++n;
    return n;
}

int position(const Obj &step,const QString &name,int count)
{
    const int n=step.value(name).toInt(-1);
    ensure(n>=0 && n<count,"Invalid particle "+name);
    return n;
}

Obj rowFrom(const Arr &library,const QString &section,const QString &name)
{
    for (const auto &v : library) {
        auto item=v.toObject();
        if (item.value("section")==section && item.value("name")==name)
            return item.value("data").toObject();
    }
    throw Error("Choose a template from the selected particle library: "+name);
}

Obj applyOne(Obj p,const Obj &cmd,const Arr &library)
{
    const auto op=cmd.value("op").toString(),section=cmd.value("section").toString();
    const auto values=cmd.value("values").toObject();
    QStringList fields{"op","node","section"};
    if (section=="system") {
        allowed(cmd,fields+QStringList{"values"});
        ensure(op=="set","Use set for particle system settings");
        return change(section,p,values);
    }
    const bool list=lists.contains(section);
    ensure(list || section=="children" || section=="controlpoint","Unknown particle section");
    auto rows=p.value(section).toArray();
    if (op=="add") {
        allowed(cmd,fields+QStringList{"name","values"});
        ensure(list && rows.size()<256,"Cannot add to this particle section");
        auto row=rowFrom(library,section,cmd.value("name").toString());
        if (section=="renderer") ensure(rows.isEmpty(),"Replace the active renderer first");
        row.insert("id",nextRow(p));
        rows.append(values.isEmpty() ? row : change(section,row,values));
    } else {
        fields.append("index");
        const bool control=section=="controlpoint";
        const int index=position(cmd,"index",control ? 8 : rows.size());
        if (control) {
            ensure(index>0,"Control point 0 is the particle origin");
            for (int i=0;i<rows.size();++i)
                ensure(rows.at(i).toObject().value("id").toInt(-1)==i,"Unsupported control point ordering");
            if (index>=rows.size()) {
                while (rows.size()<8)
                    rows.append(Obj{{"id",rows.size()},{"flags",0},{"offset","0 0 0"}});
            }
        }
        auto row=rows.at(index).toObject();
        if (op=="set") {
            allowed(cmd,fields+QStringList{"values"});
            rows.replace(index,change(section,row,values));
        } else if (op=="move") {
            allowed(cmd,fields+QStringList{"to"});
            ensure(list,"Cannot reorder child paths or control points");
            const auto to=position(cmd,"to",rows.size());
            rows.removeAt(index);
            rows.insert(to,row);
        } else if (op=="replace") {
            allowed(cmd,fields+QStringList{"name","values"});
            ensure(list,"Cannot replace child paths or control points");
            auto replacement=rowFrom(library,section,cmd.value("name").toString());
            if (row.value("name")=="lifetimerandom")
                ensure(replacement.value("name")=="lifetimerandom","Keep the lifetime initializer");
            if (row.contains("id")) replacement.insert("id",row.value("id"));
            rows.replace(index,values.isEmpty() ? replacement : change(section,replacement,values));
        } else if (op=="duplicate") {
            allowed(cmd,fields);
            ensure(list && rows.size()<256 && section!="renderer","Cannot duplicate this particle element");
            row.insert("id",nextRow(p));
            rows.insert(index+1,row);
        } else if (op=="remove") {
            allowed(cmd,fields);
            ensure(list && (section!="emitter" || rows.size()>1),"Cannot delete this particle element");
            rows.removeAt(index);
            if (row.value("name")=="lifetimerandom")
                ensure(std::any_of(rows.cbegin(),rows.cend(),[](const auto &r) {
                    return r.toObject().value("name")=="lifetimerandom";
                }),"Keep at least one lifetime initializer");
        } else throw Error("Unknown particle operation: "+op);
    }
    p.insert(section,rows);
    return p;
}

// Replace edited leaves without reformatting unrelated sections or children.
// Structural row edits rebuild only their enclosing array.
QByteArray adjusted(const QByteArray &source,const Obj &before,const Obj &after)
{
    QList<json::Patch> parts;
    auto replaceFields=[&](const QStringList &path,const Obj &old,const Obj &updated) {
        Obj added;
        for (auto i=updated.constBegin();i!=updated.constEnd();++i) {
            if (!old.contains(i.key())) added.insert(i.key(),i.value());
            else if (old.value(i.key())!=i.value())
                parts.append(json::replacement(source,path+QStringList{i.key()},i.value()));
        }
        if (!added.isEmpty()) parts.append(json::insertMembers(source,path,added));
    };
    Obj simple;
    for (auto i=after.constBegin();i!=after.constEnd();++i) {
        const auto prev=before.value(i.key());
        if (prev==i.value()) continue;
        if (!prev.isArray() || !i.value().isArray() || prev.toArray().size()!=i.value().toArray().size()) {
            simple.insert(i.key(),i.value());
            continue;
        }
        const auto original=prev.toArray(),now=i.value().toArray();
        for (int j=0;j<now.size();++j) {
            const auto entry=original.at(j).toObject(),value=now.at(j).toObject();
            if (entry==value) continue;
            const QStringList where{i.key(),QString::number(j)};
            const auto keys=entry.keys();
            if (entry.value("name")!=value.value("name") || entry.value("id")!=value.value("id") ||
                std::any_of(keys.cbegin(),keys.cend(),[&](const QString &k){return !value.contains(k);}))
                parts.append(json::replacement(source,where,value));
            else replaceFields(where,entry,value);
        }
    }
    replaceFields({},before,simple);
    auto result=source;
    std::sort(parts.begin(),parts.end(),[](const auto &a,const auto &b){return a.offset>b.offset;});
    for (const auto &p : std::as_const(parts)) result.replace(p.offset,p.before.size(),p.after);
    ensure(result.size()<=Limit && json::object(result,"particle") == after,"Inconsistent particle edit");
    return result;
}

QString stageFile(const QByteArray &bytes,const Graph &g,Files &added)
{
    const auto stem="particles/wpe/particle_"+digest(bytes).left(24);
    for (int i=0;i<2048;++i) {
        const auto candidate=stem+(i ? "_"+QString::number(i) : QString())+".json";
        if (added.contains(candidate)) {
            if (added.value(candidate)==bytes) return candidate;
            continue;
        }
        if (g.paths.contains(candidate.toCaseFolded())) {
            if (g.paths.value(candidate.toCaseFolded())==candidate && g.sizes.value(candidate)==bytes.size() &&
                g.doc.assets().readEntry(candidate,Limit)==bytes)
                return candidate;
            continue;
        }
        added.insert(candidate,bytes);
        return candidate;
    }
    throw Error("Unable to allocate a separate particle resource");
}
} // namespace

Arr hierarchy(Document &doc,qint64 id,const QString &assets)
{
    Graph graph(doc,assets);
    graph.read(doc.get(id,"/particle").toString(),{},{});
    return graph.nodes;
}

Obj inspect(Document &doc,qint64 id,const QString &assets)
{
    return Graph(doc,assets).load(id,assets);
}

Obj fields(const Obj &state,const QString &path,const QString &section,int index)
{
    Obj def;
    for (const auto &v : state.value("nodes").toArray()) {
        const auto item=v.toObject();
        if (item.value("node")==path) {
            def=item.value("definition").toObject();
            break;
        }
    }
    ensure(!def.isEmpty(),"Unknown particle system: "+path);
    Obj row;
    bool writable=!state.value("locked").toBool();
    if (section=="system" || section=="instance") {
        ensure(index==-1,"Index is only for an element");
        ensure(section!="instance" || path.isEmpty(),"Choose the root for instance settings");
        row=section=="system" ? def : state.value("instance").toObject();
        if (section=="instance") writable&=state.value("instanceEditable").toBool();
    } else {
        const bool control=section=="controlpoint";
        const auto list=def.value(section).toArray();
        ensure(lists.contains(section) || section=="children" || control,"Unknown particle section");
        ensure(index>=0 && index<(control ? 8 : list.size()),"Invalid particle row");
        if (control) {
            for (int i=0;i<list.size();++i)
                writable&=list.at(i).toObject().value("id").toInt(-1)==i;
            writable&=index!=0;
        }
        row=index<list.size() ? list.at(index).toObject() : Obj{{"id",index}};
    }
    Arr entries;
    for (const auto &v : parameters(section,row)) {
        auto spec=v.toObject();
        const auto key=spec.value("key").toString();
        const auto kind=spec.value("kind").toString();
        auto value=row.value(key);
        bool supported=writable;
        if (section=="controlpoint" && key=="pointer") {
            const auto flags=row.value("flags");
            const auto legacy=row.value("locktopointer");
            const int bits=flags.toInt();
            supported&=(flags.isUndefined() || flags.toInt(-1)>=0) && (legacy.isBool() || legacy.isUndefined());
            value=legacy.toBool(false) || (bits&1)!=0;
        } else {
            if (section=="instance" && value.isObject()) {
                spec.insert("binding",value);
                value=value.toObject().value("value");
                supported&=!value.isUndefined() && !value.isNull();
            }
            if (!value.isUndefined() && !value.isNull()) {
                if (kind=="boolean") supported&=value.isBool();
                else if (kind.startsWith("vec")) supported&=value.isString();
                else supported&=value.isDouble();
            }
        }
        spec.insert("writable",supported);
        spec.insert("value",value);
        entries.append(spec);
    }
    return {{"node",path},{"section",section},{"index",index},{"parameters",entries},{"writable",writable}};
}

Obj preview(Obj state,const Arr &steps)
{
    ensure(!steps.isEmpty() && steps.size()<=MaxSteps,"Expected 1 to 512 particle edits");
    ensure(!state.value("locked").toBool(),"Layer is locked");
    auto nodes=state.value("nodes").toArray();
    const auto presets=state.value("templates").toArray();
    auto instance=state.value("instance").toObject();
    QHash<QString,int> map;
    for (int n=0;n<nodes.size();++n) map.insert(nodes.at(n).toObject().value("node").toString(),n);
    for (const auto &v : steps) {
        ensure(v.isObject(),"Expected a particle edit object");
        const auto command=v.toObject();
        ensure(!command.contains("values") || command.value("values").isObject(),"Expected a particle parameter object");
        ensure(!command.contains("node") || command.value("node").isString(),"Invalid particle node");
        const auto path=command.value("node").toString();
        ensure(map.contains(path),"Unknown particle node: "+path);
        if (command.value("section")=="instance") {
            allowed(command,{"node","op","section","values"});
            ensure(path.isEmpty() && command.value("op")=="set" && state.value("instanceEditable").toBool(),
                   "Only the root particle layer has instance settings");
            instance=change("instance",instance,command.value("values").toObject());
        } else {
            const int n=map.value(path);
            auto item=nodes.at(n).toObject();
            auto def=applyOne(item.value("definition").toObject(),command,presets);
            item.insert("definition",def);
            nodes.replace(n,item);
        }
    }
    state.insert("changed",nodes!=state.value("nodes").toArray() || instance!=state.value("instance").toObject());
    state.insert("nodes",nodes);
    state.insert("instance",instance);
    return state;
}

Obj edit(Document &doc,qint64 id,const QString &assets,const Arr &steps,const QString &expected)
{
    Graph g(doc,assets);
    const auto original=g.load(id,assets);
    ensure(expected.isEmpty() || original.value("signature")==expected,"Particle layer or templates changed. Reopen the particle editor");
    const auto state=preview(original,steps);
    const bool changed=state.value("changed").toBool();
    QString root=original.value("file").toString();
    Files added;
    if (changed) {
        QHash<QString,QString> replacement;
        const auto nodes=state.value("nodes").toArray();
        qint64 total=0;
        for (int n=nodes.size()-1;n>=0;--n) {
            const auto item=nodes.at(n).toObject();
            const auto file=item.value("file").toString(),here=item.value("node").toString();
            auto p=item.value("definition").toObject();
            auto children=p.value("children").toArray();
            for (int j=0;j<children.size();++j) {
                const auto child=address(here,j);
                if (!replacement.contains(child)) continue;
                auto ref=children.at(j).toObject();
                ref.insert("name",replacement.value(child));
                children.replace(j,ref);
            }
            if (!children.isEmpty()) p.insert("children",children);
            if (p==g.objects.value(file)) continue;
            const auto data=adjusted(g.bytes.value(file),g.objects.value(file),p);
            g.total+=data.size()-g.bytes.value(file).size();
            ensure(g.total<=Total,"Expanded particle data exceeds 8 MiB");
            total+=data.size();
            ensure(total<=Total,"Particle changes exceed 8 MiB");
            replacement.insert(here,stageFile(data,g,added));
        }
        if (replacement.contains("")) root=replacement.value("");
        auto instance=state.value("instance").toObject();
        const bool instanceChanged=instance!=original.value("instance").toObject();
        if (instanceChanged && !instance.contains("id")) instance.insert("id",nextObjectId(doc));
        doc.commitParticle(id,root,instanceChanged ? QJsonValue(instance) : QJsonValue(QJsonValue::Undefined),added);
    }
    return {{"changed",changed},{"id",id},{"file",root},{"addedFiles",added.size()}};
}
} // namespace wpe::scene::particles

namespace wpe::scene {
void Document::commitParticle(qint64 id,const QString &file,const QJsonValue &overrides,
                              const QMap<QString,QByteArray> &files)
{
    if (locked(id)) throw pkg::Error("Layer is locked");
    const int i=order(id);
    auto expected=layer(i);
    if (!expected.value("particle").isString()) throw pkg::Error("Expected a particle layer");
    const QStringList base{"objects",QString::number(i)};
    QList<json::Patch> patches;
    if (file!=expected.value("particle")) {
        expected.insert("particle",file);
        patches.append(json::replacement(m_raw,base+QStringList{"particle"},file));
    }
    if (!overrides.isUndefined()) {
        const QString key="instanceoverride";
        patches.append(expected.contains(key) ? json::replacement(m_raw,base+QStringList{key},overrides)
                                              : json::insertMembers(m_raw,base,{{key,overrides}}));
        expected.insert(key,overrides);
    }
    commit(base,expected,patches,"Edit particle system",files.isEmpty() ? nullptr : &files,true);
}
} // namespace wpe::scene
