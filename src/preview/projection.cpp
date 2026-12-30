// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "projection.h"
#include "scene/authoring.h"
#include "scene/assets.h"
#include <QCryptographicHash>
#include <utility>
#include <cmath>

namespace wpe {
using pkg::Error;
namespace {
bool controlled(const QJsonValue &value)
{
    const auto wrapper=value.toObject();
    return wrapper.contains("user") || wrapper.contains("script") || wrapper.contains("animation");
}

QJsonValue bound(const QJsonObject &properties, const QJsonValue &raw)
{
    const auto wrapper=raw.toObject();
    if (wrapper.contains("script") || wrapper.contains("animation")) return {};
    const auto user=wrapper.value("user");
    const auto key=user.isString() ? user.toString() : user.toObject().value("name").toString();
    if (key.isEmpty()) return {};
    const auto value=properties.value(key).toObject().value("value");
    if (value.isUndefined() || value.isNull()) return {};
    if (user.isObject()) {
        const auto condition=user.toObject().value("condition");
        if (!condition.isString() || !wrapper.value("value").isBool()) return {};
        return QJsonValue(value.toVariant().toString()==condition.toString());
    }
    return value;
}

bool resolvePosition(QJsonObject &object,const QJsonObject &controls,const QSize &size)
{
    auto origin=object.value("origin").toObject();
    if (!origin.contains("script") || origin.contains("animation")) return false;
    // Recognize only the audited script, including its initializers. A new
    // statement outside update(), or a dynamic slider, must not be trusted.
    const auto source=origin.value("script").toString().replace("\r\n","\n").toUtf8();
    // S12/S13 also store this exact function without its final newline.
    const auto digest=QCryptographicHash::hash(source,QCryptographicHash::Sha256).toHex();
    if (digest!="151da98895ccdaed35fc14326b216b91b87afa7cd94c8a8dbfe12dec297667fd" &&
        digest!="22236ae7135a5a70d84c1a60e703e71bb1d2a27983b02f21c714c95b5de9efd3") return false;
    auto vector=plain(origin).toString().simplified().split(' ');
    if (vector.size()!=3) return false;
    const auto sliders=origin.value("scriptproperties").toObject();
    for (int i=0;i<2;++i) {
        const auto slider=sliders.value(i==0 ? "x" : "y");
        const auto ratio=controlled(slider) ? bound(controls,slider) : plain(slider);
        if (!ratio.isDouble() || std::abs(ratio.toDouble())>100.) return false;
        vector[i]=QString::number(ratio.toDouble()*(i==0 ? size.width() : size.height()),'g',16);
    }
    origin.insert("value",vector.join(' '));
    object.insert("origin",origin);
    return true;
}

QString pathStatus(scene::Document &doc,const QString &root,const QString &file,int &count)
{
    if (file.isEmpty()) return "none";
    constexpr int limit=8*1024*1024;
    try {
        QByteArray raw;
        bool found=false;
        for (const auto &entry : doc.assets().entries()) if (entry.path==file) {
            found=true;
            raw=doc.assets().readEntry(file,limit);
            break;
        }
        if (!found) {
            if (root.isEmpty()) return "library-unchecked";
            raw=scene::AssetCatalog(doc,root).supplement(file,limit);
        }
        const auto paths=scene::json::object(raw,file).value("paths");
        if (!paths.isArray()) return "unknown-format";
        count=paths.toArray().size();
        return count==0 ? "empty" : "native";
    } catch (const Error &) { return "unreadable"; }
}

QString vectorText(double x,double y)
{
    return QString::number(x,'g',16)+" "+QString::number(y,'g',16)+" 500";
}
} // namespace

Projection projectDefaults(scene::Document &doc,const QString &assetRoot)
{
    auto root=doc.get({},"").toObject();
    auto objects=root.value("objects").toArray();
    const auto controls=doc.controls();
    const auto saved=Layout::from(root);
    QJsonArray resolved, pending, unbound, cameras, rows;
    int assignments=0;
    for (int i=0;i<objects.size();++i) {
        auto object=objects.at(i).toObject();
        const auto id=object.value("id");
        for (const auto &key : {"visible","alpha","scale","color","zoom","fov","pointsize","text","font"}) {
            const auto field=object.value(key);
            if (!field.toObject().contains("user")) continue;
            auto value=bound(controls,field);
            if (qstrcmp(key,"scale")==0 && value.isDouble()) {
                const auto n=QString::number(value.toDouble(),'g',16);
                value=n+" "+n+" "+n;
            }
            if (value.isNull() || value.type()!=plain(field).type()) {
                unbound.append(QJsonObject{{"id",id},{"key",key}});
                continue;
            }
            auto wrapper=field.toObject();
            wrapper.insert("value",value);
            object.insert(key,wrapper);
            ++assignments;
        }
        if (object.value("origin").toObject().contains("script")) {
            if (resolvePosition(object,controls,saved.size)) resolved.append(id);
            else {
                pending.append(id);
                const auto inputs=object.value("origin").toObject().value("scriptproperties").toObject();
                for (auto it=inputs.begin();it!=inputs.end();++it) {
                    const auto user=it.value().toObject().value("user").toString();
                    if (!user.isEmpty() && !controls.contains(user))
                        unbound.append(QJsonObject{{"id",id},{"key","origin.scriptproperties."+it.key()},{"user",user}});
                }
            }
        }
        objects.replace(i,object);
    }
    root.insert("objects",objects);
    auto layout=Layout::from(root);
    scene::ObjectId active;
    double zoom=1;
    QPointF offset;
    bool supported=true;
    for (const auto &layer : std::as_const(layout.layers)) {
        const auto &o=layer.object;
        if (!o.contains("camera")) continue;
        const auto path=plain(o.value("path")).toString();
        int count=0;
        const auto state=pathStatus(doc,assetRoot,path,count);
        const auto z=plain(o.value("zoom")).toDouble(1);
        const auto &base=saved.at(layer.id);
        QJsonObject camera{{"id",layer.id},{"name",o.value("name")},{"path",path},{"pathState",state},
            {"paths",count},{"type",plain(o.value("camera"))},{"visible",layer.visible},
            {"x",layer.pose.origin.x()},{"y",layer.pose.origin.y()},{"zoom",z},
            {"fov",plain(o.value("fov")).toDouble(50)},{"locked",layer.locked},
            {"savedX",base.pose.origin.x()},{"savedY",base.pose.origin.y()}};
        for (const auto key : {"origin","visible","zoom","fov"})
            camera.insert(QString(key)+"Controlled",controlled(o.value(key)));
        cameras.append(camera);
        if (!layer.visible) continue;
        active=layer.id;
        offset=layer.pose.origin;
        zoom=z;
        supported=plain(o.value("camera"))=="default" && !o.contains("parent") &&
                  !pending.contains(layer.id) && !layer.pose.rotation && z>=0.01 && z<=100;
    }
    if (active && supported) {
        const auto c=QPointF(layout.size.width()*.5,layout.size.height()*.5);
        layout.view=QTransform(zoom,0,0,zoom,c.x()*(1-zoom)-offset.x()*zoom,
                               c.y()*(1-zoom)+offset.y()*zoom);
        layout.update();
    }
    for (const auto &layer : std::as_const(layout.layers)) {
        const auto old=saved.at(layer.id).anchor(), pos=layer.anchor();
        rows.append(QJsonObject{{"id",layer.id},{"name",layer.object.value("name")},
            {"savedX",old.x()},{"savedY",old.y()},{"x",pos.x()},{"y",pos.y()},
            {"visible",layer.visible && layer.opacity>0}});
    }
    QJsonObject report{{"bindings",assignments},{"unresolvedBindings",unbound},{"cameras",cameras},
         {"appliedCamera",active && supported},{"resolvedOrigins",resolved},{"runtimeOrigins",pending},
         {"layers",rows},{"mode","project-defaults"},{"scriptsExecuted",false}};
    if (active) report.insert("activeCamera",*active);
    return {std::move(layout),report};
}

QJsonObject editCamera(scene::Document &doc,const QJsonObject &args)
{
    const bool create=!args.contains("id");
    const auto id=create ? scene::nextObjectId(doc) : args.value("id").toInteger();
    const auto old=create ? QJsonObject{} : doc.get(id,"").toObject();
    if (!create && plain(old.value("camera"))!="default") throw Error("Select a default camera");
    if (!create && doc.locked(id)) throw Error("Layer is locked");
    QJsonObject fields;
    if (args.contains("x")!=args.contains("y")) throw Error("Specify both camera coordinates");
    if (args.contains("x")) {
        if (create) fields.insert("origin",vectorText(args.value("x").toDouble(),args.value("y").toDouble()));
        else fields=Layout::from(doc).at(id).pose.updated(old,{{"x",args.value("x")},{"y",args.value("y")}});
    }
    for (const auto key : {"zoom","fov","visible"}) if (args.contains(key)) fields.insert(key,args.value(key));
    for (auto it=fields.begin();it!=fields.end();++it)
        if (controlled(old.value(it.key()))) throw Error("Edit the camera binding or script first: "+it.key());
    const double z=fields.value("zoom").toDouble(1), fov=fields.value("fov").toDouble(50);
    if (z<0.01 || z>100 || fov<1 || fov>179 || std::abs(args.value("x").toDouble())>1e7 ||
        std::abs(args.value("y").toDouble())>1e7) throw Error("Camera setting outside supported range");
    if (create) {
        QJsonObject layer{{"id",id},{"name","Camera"},{"origin","0 0 500"},{"camera","default"},
                          {"zoom",1},{"fov",50},{"visible",true},{"solid",true}};
        for (auto it=fields.begin();it!=fields.end();++it) layer.insert(it.key(),it.value());
        doc.appendLayer(layer,{});
    } else {
        if (fields.isEmpty()) throw Error("Specify at least one camera setting");
        doc.setLayerProperties(id,fields);
    }
    return {{"id",id},{"created",create},{"camera",doc.get(id,"")}};
}
} // namespace wpe
