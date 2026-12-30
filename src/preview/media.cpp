// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "media.h"
#include "scene/authoring.h"
#include "scene/assets.h"
#include <QRawFont>
#include "texture/texture.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QtEndian>

namespace wpe {
using pkg::Error;
namespace {
QString descriptor(const QString &source)
{
    const QFileInfo file(source);
    if (file.isDir()) return QDir(source).filePath("project.json");
    if (file.fileName().compare("project.json",Qt::CaseInsensitive)==0) return source;
    return {};
}

QJsonObject metadata(const QString &name)
{
    QFile file(name);
    pkg::openAssetInput(file);
    constexpr qint64 limit=32*1024*1024;
    if (file.size()>limit) throw Error("Video project metadata exceeds limit");
    const auto data=file.read(limit+1);
    if (data.size()!=file.size() || data.size()>limit) throw Error("Incomplete project metadata");
    return scene::json::object(data,"project.json");
}

// Check top-level extents before accepting the first decodable frame. The
// source file is never opened by FFmpeg, which receives a private snapshot.
void checkBoxes(QFile &file)
{
    quint64 pos=0;
    const quint64 length=file.size();
    bool data=false,index=false;
    for (int count=0;pos<length;++count) {
        if (count>=100000 || length-pos<8 || !file.seek(qint64(pos))) throw Error("Invalid MP4 box range");
        const auto header=file.read(16);
        if (header.size()<8) throw Error("Truncated MP4 header");
        const auto type=header.mid(4,4);
        if (pos==0 && type!="ftyp") throw Error("Expected an MP4 file type box");
        quint64 size=qFromBigEndian<quint32>(header.constData());
        quint64 minimum=8;
        if (size==1) {
            if (header.size()!=16) throw Error("Truncated MP4 extended box");
            size=qFromBigEndian<quint64>(header.constData()+8);
            minimum=16;
        } else if (!size) size=length-pos;
        if (size<minimum || size>length-pos) throw Error("Invalid MP4 box size");
        data |= type=="mdat" && size>minimum;
        index |= type=="moov" && size>minimum;
        pos+=size;
    }
    if (!data || !index) throw Error("MP4 requires a movie index and media data");
}

QByteArray videoHeader(QSize size,quint32 bytes)
{
    QByteArray header("TEXV0005\0TEXI0001\0",18);
    auto number=[&](quint32 value) {
        const auto le=qToLittleEndian(value);
        header.append(reinterpret_cast<const char *>(&le),4);
    };
    number(0); number(34);
    number(size.width()); number(size.height());
    number(size.width()); number(size.height());
    number(0);
    header.append("TEXB0003\0",9);
    number(1); number(0xffffffffu); number(1);
    number(size.width()); number(size.height());
    number(0); number(0); number(bytes);
    return header;
}

QByteArray compact(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
} // namespace

VideoInput VideoInput::read(const QString &input)
{
    VideoInput result;
    auto fileName=input;
    const auto path=descriptor(input);
    if (!path.isEmpty()) {
        const auto project=metadata(path);
        if (project.value("type").toString().trimmed().compare("video",Qt::CaseInsensitive))
            throw Error("Expected a Video project or MP4");
        const auto movie=project.value("file").toString();
        // Only a file directly adjacent to the chosen project.json. Do not
        // follow workshop IDs, sibling directories, aliases or drive names.
        static const QRegularExpression unsafe(R"rx([<>:"/\\|?*\x00-\x1f]|^(?:con|prn|aux|nul|clock\$|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *\.)rx",
                                              QRegularExpression::CaseInsensitiveOption);
        if (movie.size()>255 || !movie.endsWith(".mp4",Qt::CaseInsensitive) || unsafe.match(movie).hasMatch())
            throw Error("Video project requires a local MP4 file name");
        const auto parent=QFileInfo(path).absoluteDir();
        fileName=parent.filePath(movie);
        result.projectDirectory=parent.canonicalPath();
        if (result.projectDirectory.isEmpty()) throw Error("Invalid Video project directory");
    }
    if (!fileName.endsWith(".mp4",Qt::CaseInsensitive)) throw Error("Expected an MP4 video");
    QFile file(fileName);
    try { pkg::openAssetInput(file); }
    catch (const Error &) {
        throw Error("Missing, linked or unreadable MP4: "+QFileInfo(fileName).fileName());
    }
    const auto length=file.size();
    if (length<24 || length>texture::MaxMovie) throw Error("MP4 file size must be between 24 bytes and 1 GiB");
    result.name=QFileInfo(fileName).completeBaseName().trimmed();
    if (result.name.isEmpty()) result.name="Video";
    auto staged=std::make_shared<QTemporaryFile>();
    if (!staged->open()) throw Error("Cannot create private MP4 snapshot");
    for (qint64 pos=0;pos<length;) {
        const auto n=qMin<qint64>(4*1024*1024,length-pos);
        const auto data=file.read(n);
        if (data.size()!=n || staged->write(data)!=n) throw Error("Incomplete MP4 snapshot, check free disk space");
        pos+=n;
    }
    if (file.size()!=length || !staged->flush() || staged->size()!=length) throw Error("MP4 changed during import");
    checkBoxes(*staged);
    result.size=texture::inspectMovie(staged->fileName());
    result.payload={videoHeader(result.size,quint32(length)),staged,length};
    return result;
}

QJsonObject VideoInput::insert(scene::Document &doc,const QString &overrideName,scene::ObjectId replace) const
{
    const auto label=overrideName.isEmpty() ? name : overrideName.trimmed();
    if (label.isEmpty() || label.size()>255 || label.contains(QChar::Null)) throw Error("Invalid video layer name");
    const auto id=replace ? *replace : scene::nextObjectId(doc);
    const auto projection=doc.get({},"").toObject().value("general").toObject().value("orthogonalprojection").toObject();
    const auto width=projection.value("width").toInt(1920);
    const auto height=projection.value("height").toInt(1080);
    if (width<=0 || height<=0 || size.isEmpty()) throw Error("Invalid dimensions for video import");
    const auto scale=qMin(1.,qMin(double(width)/size.width(),double(height)/size.height()));
    const auto [stem,model,material,tex]=scene::visualPaths(doc,"wpe_video_",id);
    const QJsonObject pass{{"shader","genericimage2"},{"textures",QJsonArray{stem}},
        {"blending","translucent"},{"cullmode","nocull"},{"combos",QJsonObject{{"VERSION",2}}},
        {"depthtest","disabled"},{"depthwrite","disabled"}};
    const QMap<QString,QByteArray> files{
        {model,compact({{"material",material},{"nopadding",true},{"width",size.width()},{"height",size.height()}})},
        {material,compact({{"passes",QJsonArray{pass}}})}};
    const auto origin=QString("%1 %2 0").arg(width/2.).arg(height/2.);
    const auto scaleText=QString::number(scale,'g',15);
    scene::assignVisual(doc,replace,{{"id",id},{"name",label},{"image",model},{"origin",origin},{"castshadow",false},
                     {"size",QString("%1 %2").arg(size.width()).arg(size.height())},
                     {"scale",scaleText+" "+scaleText+" 1"}},files,{{tex,payload}});
    return {{"id",id},{"name",label},{"texture",tex},{"material",material},{"model",model},
            {"width",size.width()},{"height",size.height()},{"scale",scale},{"bytes",payload.length},
            {"sourceType",projectDirectory.isEmpty() ? "mp4" : "video"},{"transcoded",false}};
}

QJsonObject replaceMedia(scene::Document &doc,qint64 id,const QString &source)
{
    const auto old=scene::replacementTarget(doc,id);
    const auto previous=doc.get(id,"").toObject();
    const auto video=source.endsWith(".mp4",Qt::CaseInsensitive) || !descriptor(source).isEmpty();
    auto result=video ? VideoInput::read(source).insert(doc,"Video",id) : scene::importImage(doc,source,"Image",id);
    result.remove("scale"); // Scale remains whatever the original layer stored.
    result.insert("name",previous.value("name"));
    result.insert("previousModel",old);
    result.insert("media",video ? "video" : "image");
    return result;
}

QJsonObject restoreAsset(scene::Document &doc,const QString &root,const QString &target,const QString &source)
{
    // Re-resolve immediately before staging. Never let the caller nominate
    // an arbitrary archive path or shadow an existing engine component.
    if (root.isEmpty()) throw Error("Check the selected engine asset library first");
    scene::AssetCatalog catalog(doc,root);
    QJsonObject item;
    for (const auto &v : catalog.gaps(catalog.list())) {
        if (v.toObject().value("path")==target) { item=v.toObject(); break; }
    }
    if (item.isEmpty()) throw Error("Not a missing project dependency");
    if (!item.value("restorable").toBool()) throw Error("Cannot restore this asset: "+item.value("reason").toString());
    const auto format=item.value("format").toString();
    const auto ext=QFileInfo(source).suffix().toLower();
    QByteArray bytes;
    if (format=="texture" && ext!="tex") {
        bytes=scene::imageTexture(source); // same lossless RGBA8 TEX encoder as a new image
    } else {
        QFile file(source);
        pkg::openAssetInput(file);
        const int limit=(format=="font" ? 32 : format=="json" ? 16 : 256)*1024*1024;
        if (file.size()<=0 || file.size()>limit) throw Error("Invalid asset size");
        bytes=file.read(limit);
        if (file.size()!=bytes.size()) throw Error("Incomplete asset");
    }
    if (format=="font") {
        if (QFileInfo(target).suffix().toLower()!=ext || !QRawFont(bytes,16).isValid())
            throw Error("Expected a matching TTF or OTF font");
    } else if (format=="json") {
        if (ext!="json") throw Error("Expected a JSON resource");
        const auto obj=scene::json::object(bytes,target);
        if (target.startsWith("models/") && !obj.value("material").isString())
            throw Error("Expected a model with a material");
        if ((target.startsWith("materials/") || target.startsWith("effects/")) && obj.value("passes").toArray().isEmpty())
            throw Error("Expected resource passes");
        if (target.startsWith("scripts/") && !obj.value("paths").isArray())
            throw Error("Expected a camera path file");
        if (target.startsWith("particles/") && !(obj.contains("emitter") || obj.contains("children") ||
            obj.contains("operator") || obj.contains("material"))) throw Error("Expected a particle definition");
    } else if (format=="texture") {
        pkg::Archive temporary("PKGV0024","{}");
        temporary.prepareAppend({{target,bytes}},2).apply(true);
        texture::Store check(temporary);
        const auto info=check.info(target);
        if (check.image(target).isNull()) throw Error("Cannot decode replacement texture");
        item.insert("codec",info.codec);
    } else throw Error("Unsupported dependency format");
    doc.appendAsset(target,bytes);
    item.remove("restorable");
    item.remove("reason");
    item.insert("resolution","package");
    item.insert("bytes",bytes.size());
    return item;
}

OpenedDocument openEditable(const QString &source,const QString &project)
{
    const auto desc=descriptor(source);
    const auto manifest=QFileInfo(desc).absoluteDir().filePath("wpe-package.json");
    const bool video=project.isEmpty() && ((!desc.isEmpty() && !QFileInfo::exists(manifest) &&
        QFileInfo::exists(desc) && metadata(desc).value("type").toString().trimmed().compare("video",Qt::CaseInsensitive)==0)
        || (desc.isEmpty() && source.endsWith(".mp4",Qt::CaseInsensitive)));
    if (!video) return {std::make_unique<scene::Document>(source,project),{}};
    const auto clip=VideoInput::read(source);
    auto doc=std::make_unique<scene::Document>(clip.name,clip.size.width(),clip.size.height(),"#000000");
    if (!clip.projectDirectory.isEmpty()) doc->protectSource(clip.projectDirectory);
    auto layer=clip.insert(*doc);
    return {std::move(doc),layer};
}
} // namespace wpe
