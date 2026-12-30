// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "typography.h"
#include "authoring.h"
#include <QColor>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QRawFont>
#include <QRegularExpression>
#include <cmath>

namespace wpe::scene {
using pkg::Error;
namespace {
QString number(double n) { return QString::number(n,'g',15); }

QJsonValue scalar(QJsonValue value)
{
    return value.isObject() ? value.toObject().value("value") : value;
}

QString rgb(const QString &hex)
{
    static const QRegularExpression pattern(R"(\A#[a-fA-F0-9]{6}\z)");
    if (!pattern.match(hex).hasMatch()) throw Error("Expected #RRGGBB color");
    const QColor c(hex);
    return number(c.red()/255.)+" "+number(c.green()/255.)+" "+number(c.blue()/255.);
}

QString importFont(Document &doc,const QString &input,QByteArray &bytes,QMap<QString,QByteArray> &files)
{
    const auto suffix=QFileInfo(input).suffix().toLower();
    if (suffix!="ttf" && suffix!="otf") throw Error("Expected a TTF or OTF font");
    QFile file(input);
    pkg::openAssetInput(file);
    constexpr int limit=32*1024*1024;
    if (file.size()<12 || file.size()>limit) throw Error("Invalid font file size");
    bytes=file.read(limit);
    if (bytes.size()!=file.size() || !(bytes.startsWith(QByteArray("\0\1\0\0",4)) || bytes.startsWith("OTTO")
        || bytes.startsWith("true")) || !QRawFont(bytes,16).isValid())
        throw Error("Cannot decode TTF or OTF font");
    const QString hash=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
    const auto path="fonts/wpe_"+hash+"."+suffix;
    for (const auto &entry : doc.assets().entries()) {
        if (entry.path.compare(path,Qt::CaseInsensitive)) continue;
        if (entry.path!=path || doc.assets().readEntry(entry.path,limit)!=bytes)
            throw Error("Conflicting packaged font");
        return path;
    }
    files.insert(path,bytes);
    return path;
}

QString pairOf(const QJsonValue &previous,const QJsonObject &args,const QString &a,const QString &b,
               double fallback,double minimum,double maximum)
{
    const auto parts=previous.toString().simplified().split(' ',Qt::SkipEmptyParts);
    auto read=[&](const QString &key,int i) {
        double n=fallback;
        if (args.contains(key)) n=args.value(key).toDouble(maximum+1);
        else if (previous.isDouble()) n=previous.toDouble();
        else if (!previous.isUndefined()) {
            bool ok=false;
            n=parts.value(i).toDouble(&ok);
            if (parts.size()!=2 || !ok) throw Error("Invalid existing layer vector");
        }
        if (!std::isfinite(n) || n<minimum || n>maximum) throw Error("Invalid value: "+key);
        return n;
    };
    return number(read(a,0))+" "+number(read(b,1));
}
} // namespace

QJsonObject designLayer(Document &doc,const QString &kind,ObjectId id,const QJsonObject &args,TextSample *draft)
{
    const bool text=kind=="text";
    const bool solid=kind=="solid";
    if (!text && !solid && kind!="compose") throw Error("Unknown layer type");
    const auto identifier=id ? *id : nextObjectId(doc);
    QJsonObject layer;
    const auto model="models/util/"+kind+"layer.json";
    if (id) {
        if (doc.locked(identifier)) throw Error("Layer is locked");
        layer=doc.get(identifier,"").toObject();
        if (text ? !scalar(layer.value("text")).isString() : scalar(layer.value("image"))!=model)
            throw Error("Selected layer has a different type");
    } else {
        const auto projection=doc.get({},"").toObject().value("general").toObject().value("orthogonalprojection").toObject();
        const int w=projection.value("width").toInt(1920),h=projection.value("height").toInt(1080);
        if (w<=0 || h<=0) throw Error("Invalid canvas dimensions");
        layer={{"id",identifier},{"origin",number(w/2.)+" "+number(h/2.)+" 0"},
               {"name",text ? "Text" : solid ? "Solid" : "Composition"},{"castshadow",false}};
        if (text) {
            layer.insert("text","");
            layer.insert("font","systemfont_arial");
            layer.insert("pointsize",qBound(1.,h/18.,32.));
            layer.insert("horizontalalign","center");
            layer.insert("verticalalign","center");
            layer.insert("padding","8 8");
            layer.insert("spacing","0 0");
            layer.insert("limitwidth",false);
            layer.insert("limitrows",false);
            layer.insert("limituseellipsis",false);
            layer.insert("maxwidth",qMin(w,500));
            layer.insert("maxrows",1);
            layer.insert("opaquebackground",false);
            layer.insert("backgroundcolor","0 0 0");
            layer.insert("backgroundbrightness",1);
            layer.insert("blockalign",false);
            layer.insert("anchor","none");
            layer.insert("color","1 1 1");
        } else {
            layer.insert("image",model);
            layer.insert("size",number(qMin(512,w))+" "+number(qMin(512,h)));
            layer.insert("solid",true);
            layer.insert("copybackground",!solid);
            if (solid) layer.insert("color","1 1 1");
        }
    }

    QJsonObject changes;
    QMap<QString,QByteArray> files;
    auto put=[&](const QString &key,const QJsonValue &v) {
        const auto original=layer.value(key);
        if (scalar(original)==v) return;
        changes.insert(key,v);
        if (original.isObject()) {
            auto wrapper=original.toObject();
            wrapper.insert("value",v);
            layer.insert(key,wrapper);
        } else layer.insert(key,v);
    };
    if (args.contains("name")) {
        auto name=args.value("name").toString().trimmed();
        if (name.isEmpty() || name.size()>255 || name.contains(QChar::Null)) throw Error("Invalid layer name");
        put("name",name);
    }
    auto real=[&](const QString &arg,const QString &key,double min,double max) {
        if (!args.contains(arg)) return;
        const auto value=args.value(arg).toDouble(max+1);
        if (!std::isfinite(value) || value<min || value>max) throw Error("Invalid value: "+arg);
        put(key,value);
    };
    auto flag=[&](const QString &arg,const QString &key) {
        if (!args.contains(arg)) return;
        if (!args.value(arg).isBool()) throw Error("Expected a boolean: "+arg);
        put(key,args.value(arg));
    };
    if (args.contains("color")) put("color",rgb(args.value("color").toString()));
    real("opacity","alpha",0,1);
    real("brightness","brightness",0,16);
    QJsonObject result{{"id",identifier},{"kind",kind},{"created",!id.has_value()}};
    if (text) {
        if (args.contains("text")) {
            auto content=args.value("text").toString();
            if (content.contains(QChar::Null) || content.size()>65536) throw Error("Invalid layer text");
            put("text",content);
        } else if (!id) throw Error("Text is required");
        real("pointSize","pointsize",1,768);
        real("backgroundBrightness","backgroundbrightness",0,16);
        real("maxWidth","maxwidth",1,32768);
        real("maxRows","maxrows",1,2048);
        flag("limitWidth","limitwidth");
        flag("limitRows","limitrows");
        flag("ellipsis","limituseellipsis");
        flag("opaqueBackground","opaquebackground");
        if (args.contains("backgroundColor")) put("backgroundcolor",rgb(args.value("backgroundColor").toString()));
        for (auto axis : {QString("horizontal"),QString("vertical")}) {
            if (!args.contains(axis)) continue;
            const auto value=args.value(axis).toString();
            if (value!="center" && (axis=="horizontal" ? value!="left" && value!="right" : value!="top" && value!="bottom"))
                throw Error("Invalid text alignment");
            put(axis+"align",value);
        }
        if (args.contains("letterSpacing") || args.contains("lineSpacing"))
            put("spacing",pairOf(scalar(layer.value("spacing")),args,"letterSpacing","lineSpacing",0,-1024,1024));
        if (args.contains("paddingX") || args.contains("paddingY")) {
            const auto old=scalar(layer.value("padding"));
            const auto pair=pairOf(old,args,"paddingX","paddingY",0,0,2048);
            if (old.isDouble()) {
                if (pair.section(' ',0,0)!=pair.section(' ',1,1)) throw Error("This legacy font uses one shared padding value");
                put("padding",pair.section(' ',0,0).toDouble());
            } else put("padding",pair);
        }
        QString source;
        QByteArray bytes;
        if (args.contains("fontPath")) {
            if (args.contains("font")) throw Error("Choose a font or import a file, not both");
            put("font",importFont(doc,args.value("fontPath").toString(),bytes,files));
            source="package";
        } else {
            if (args.contains("font")) put("font",args.value("font"));
            const auto font=scalar(layer.value("font")).toString();
            bytes=resolveFont(doc,args.value("root").toString(),font,source);
            if (args.contains("font") && source.isEmpty() && !QStringList{
                "systemfont_arial","systemfont_consolas","systemfont_comicsans"}.contains(font))
                throw Error("Choose a packaged font, engine font or supported system alias");
        }
        auto sample=typeset(layer,bytes,source,draft!=nullptr);
        const auto meta=sample.meta;
        if ((args.contains("font") || args.contains("fontPath")) && meta.value("fontSource")=="system")
            throw Error("The selected font could not be loaded");
        if (draft) {
            sample.meta.insert("opacity",qBound(0.,scalar(layer.value("alpha")).toDouble(1),1.));
            *draft=std::move(sample);
        }
        result.insert("layout",meta);
        result.insert("font",scalar(layer.value("font")));
        // The engine reflows scripted text at runtime. Never rewrite a bound
        // size, nor change the saved hint on a name/colour-only adjustment.
        static const QSet<QString> metrics{"text","font","pointsize","padding","spacing","limitwidth","maxwidth",
                                            "limitrows","maxrows","limituseellipsis"};
        if (!id || (!layer.value("size").isObject() && meta.value("fontSource")!="system" &&
                     std::any_of(metrics.cbegin(),metrics.cend(),[&](const auto &k){return changes.contains(k);})))
            put("size",number(meta.value("width").toInt())+" "+number(meta.value("height").toInt()));
    } else {
        if (args.contains("width") || args.contains("height")) {
            const auto pair=pairOf(scalar(layer.value("size")),args,"width","height",512,1,8192);
            if (pair.section(' ',0,0).toDouble()*pair.section(' ',1,1).toDouble()>32.*1024*1024)
                throw Error("Surface exceeds 32 Mi pixels");
            put("size",pair);
        }
        flag("copyBackground","copybackground");
    }
    const auto revision=doc.revision();
    if (draft) return result;
    if (!id) doc.appendLayer(layer,files);
    else if (!changes.isEmpty()) doc.design(identifier,changes,files);
    result.insert("changed",revision!=doc.revision());
    result.insert("name",scalar(layer.value("name")));
    result.insert("size",scalar(layer.value("size")));
    return result;
}
} // namespace wpe::scene
