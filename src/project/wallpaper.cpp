// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "wallpaper.h"
#include "web.h"
#include "scene/jsonedit.h"
#include "scene/properties.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QImageReader>
#include <QJsonDocument>
#include <QRegularExpression>

namespace wpe::project {
using pkg::Error;
namespace json=scene::json;
namespace {
constexpr qint64 MaxDescriptor=8*1024*1024,MaxCover=32*1024*1024;
const QString descriptor="project.json";

QByteArray load(const QString &path,qint64 max)
{
    QFile f(path);
    pkg::openAssetInput(f);
    const auto length=f.size();
    if (length<0 || length>max) throw Error("Project file too large: "+QFileInfo(path).fileName());
    const auto bytes=f.read(length+1);
    if (bytes.size()!=length || f.size()!=length) throw Error("Incomplete project file: "+QFileInfo(path).fileName());
    return bytes;
}

QString relative(const QJsonValue &v)
{
    auto path=v.toString().replace('\\','/');
    if (path.startsWith("./")) path.remove(0,2);
    pkg::checkRelativePaths({descriptor,path});
    return path;
}

QString titleText(const QJsonValue &v)
{
    static const QRegularExpression invalid(R"([\x00-\x1F\x7F])");
    const auto result=v.toString().trimmed();
    if (result.isEmpty() || result.size()>512 || invalid.match(result).hasMatch())
        throw Error("Expected a title of 1 to 512 characters");
    return result;
}

// Apply narrowly scoped JSON edits to the original UTF-8 bytes. Descriptor
// parsing checked every key (including escaped equivalents) for uniqueness.
void setField(QByteArray &raw,const QStringList &path,const QJsonValue &value)
{
    auto parent=path;
    const auto key=parent.takeLast();
    const auto old=json::at(json::object(raw,descriptor),parent).toObject().value(key);
    if (old==value) return;
    auto patch=value.isUndefined() ? json::removeMember(raw,parent,key) :
               old.isUndefined() ? json::insertMembers(raw,parent,{{key,value}}) :
                                   json::replacement(raw,path,value);
    raw.replace(patch.offset,patch.before.size(),patch.after);
    if (raw.size()>MaxDescriptor) throw Error("Edited project descriptor too large");
}

QImage decodeCover(const QByteArray &bytes,const QString &path)
{
    if (bytes.isEmpty()) throw Error("Missing wallpaper preview image");
    QBuffer input;
    input.setData(bytes);
    if (!input.open(QIODevice::ReadOnly)) throw Error("Cannot open wallpaper preview");
    QImageReader reader(&input);
    reader.setAutoTransform(true);
    const auto format=reader.format().toLower();
    const auto suffix=QFileInfo(path).suffix().toLower().toLatin1();
    if ((format!="jpeg" && format!="png" && format!="gif" && format!="bmp") ||
        (format!=suffix && !(format=="jpeg" && suffix=="jpg")))
        throw Error("Expected a PNG, GIF, JPEG or BMP preview with a matching extension");
    const auto size=reader.size();
    if (size.isEmpty() || size.width()>8192 || size.height()>8192 ||
        qint64(size.width())*size.height()>32*1024*1024) throw Error("Invalid preview image dimensions");
    auto frame=reader.read();
    if (frame.isNull()) throw Error("Cannot decode wallpaper preview image");
    return frame;
}

QByteArray forExport(QByteArray bytes,QStringList &removed)
{
    const auto meta=json::object(bytes,descriptor);
    for (const auto &key : meta.keys()) {
        const auto folded=key.toCaseFolded();
        if (folded=="workshopid" || folded=="workshopurl" || folded=="publishedfileid") {
            removed.append(key);
            setField(bytes,{key},QJsonValue::Undefined);
        }
    }
    if (!meta.contains("general")) setField(bytes,{"general"},QJsonObject{});
    if (!meta.value("general").toObject().contains("properties"))
        setField(bytes,{"general","properties"},QJsonObject{});
    const auto checked=json::uniqueObject(bytes,descriptor);
    for (const auto &key : removed)
        if (checked.contains(key)) throw Error("Could not detach Workshop identity");
    return bytes;
}

QByteArray newDescriptor(const QString &name,const QString &file)
{
    return QJsonDocument(QJsonObject{{"title",titleText(name)},{"type","video"},{"file",file},{"version",1},
               {"general",QJsonObject{{"properties",QJsonObject{
                   {"schemecolor",QJsonObject{{"type","color"},{"value","0 0 0"},
                        {"order",0},{"text","ui_browse_properties_scheme_color"}}}}}}}})
        .toJson(QJsonDocument::Indented);
}
} // namespace

class Wallpaper::Edit final : public QUndoCommand {
public:
    Edit(Wallpaper &doc,State after,const QString &label)
        : QUndoCommand(label),owner(doc),alternate(std::move(after)) {}
    void undo() override { swap(); }
    void redo() override { swap(); }
private:
    void swap()
    {
        if (owner.current.assets!=alternate.assets || owner.current.source!=alternate.source ||
                owner.current.video!=alternate.video) ++owner.mediaRevision;
        std::swap(owner.current,alternate);
        ++owner.revision;
    }
    Wallpaper &owner;
    State alternate;
};

Wallpaper::Wallpaper(const QString &input,const QString &expected)
{
    if (input.isEmpty() || input.contains(QChar::Null)) throw Error("Choose an MP4 or Video project.json");
    const QFileInfo info(input);
    if (!info.isDir() && input.endsWith(".mp4",Qt::CaseInsensitive)) {
        if (expected=="web") throw Error("Choose a Web project.json");
        current.entry=info.fileName();
        pkg::checkRelativePaths({descriptor,current.entry});
        current.source=Movie::read(input);
        current.descriptor=newDescriptor(current.source->input.name,current.entry);
        history.resetClean();
    } else {
        if (!info.isDir() && info.fileName().compare(descriptor,Qt::CaseInsensitive))
            throw Error("Choose a project directory or project.json");
        const auto root=info.isDir() ? QDir(info.absoluteFilePath()) : info.absoluteDir();
        pkg::checkInputDirectory(root.absolutePath());
        originalDirectory=root.canonicalPath();
        if (originalDirectory.isEmpty() || root.isRoot()) throw Error("Invalid project directory");
        current.descriptor=load(info.isDir() ? root.filePath(descriptor) : info.absoluteFilePath(),MaxDescriptor);
        const auto meta=json::uniqueObject(current.descriptor,descriptor);
        const auto type=meta.value("type").toString().trimmed().toLower();
        if ((type!="video" && type!="web") || (!expected.isEmpty() && expected!=type))
            throw Error(expected=="video" ? "Expected a Video wallpaper project" :
                        expected=="web" ? "Expected a Web wallpaper project" : "Expected a Video or Web wallpaper");
        const auto general=meta.value("general");
        const auto options=general.toObject().value("properties");
        if ((!general.isUndefined() && !general.isObject()) || (!options.isUndefined() && !options.isObject()))
            throw Error("Invalid general properties in wallpaper project");
        current.entry=relative(meta.value("file"));
        const auto cover=coverPath();
        if (type=="web") {
            auto library=web::load(root,current.entry);
            current.assets=std::move(library.assets);
            omitted=library.omitted;
            if (!cover.isEmpty()) {
                pkg::checkRelativePaths({descriptor,current.entry,cover});
                const auto poster=current.assets.constFind(cover);
                if (poster==current.assets.cend()) current.coverError="Missing preview image";
                else if (poster->size()>MaxCover) current.coverError="Wallpaper cover exceeds 32 MiB";
                else {
                    try { decodeCover(poster.value(),cover); }
                    catch (const Error &e) {current.coverError=QString::fromUtf8(e.what());}
                }
            }
            return;
        }
        if (!cover.isEmpty()) {
            pkg::checkRelativePaths({descriptor,current.entry,cover});
            auto path=root.absolutePath();
            for (const auto &part : cover.split('/')) {
                path+='/'+part;
                const QFileInfo item(path);
                if (!item.exists() && !item.isSymLink() && !item.isJunction()) {
                    current.coverError="Missing preview image";
                    break;
                }
                if (path!=root.filePath(cover)) pkg::checkInputDirectory(path);
            }
            if (current.coverError.isEmpty()) {
                current.assets.insert(cover,load(path,MaxCover));
                try { decodeCover(current.assets.value(cover),cover); }
                catch (const Error &e) { current.coverError=QString::fromUtf8(e.what()); }
            }
        }
        current.source=Movie::read(root.filePath(current.entry));
    }
    current.video=current.source;
    current.selection=current.source->full();
}

Wallpaper::Wallpaper(NewWeb create)
{
    current.entry="index.html";
    current.descriptor=newDescriptor(titleText(create.title),current.entry);
    setField(current.descriptor,{"type"},"web");
    setField(current.descriptor,{"version"},0);
    setField(current.descriptor,{"general","properties","schemecolor","value"},"0.11 0.18 0.27");
    current.assets.insert("index.html",R"(<!doctype html>
<html lang="zh">
<head>
    <meta charset="utf-8">
    <link rel="stylesheet" href="style.css">
    <script src="main.js" defer></script>
</head>
<body></body>
</html>
)");
    current.assets.insert("style.css",R"(body {
    margin: 0;
    background: #1c2e45;
    overflow: hidden;
}
)");
    current.assets.insert("main.js",R"(window.wallpaperPropertyListener = {
    applyUserProperties(properties) {
        if (properties.schemecolor) {
            const rgb = properties.schemecolor.value.split(' ').map(x => Math.round(Number(x) * 255));
            document.body.style.backgroundColor = 'rgb(' + rgb.join(',') + ')';
        }
    }
};
)");
    history.resetClean();
}

void Wallpaper::requireWeb() const
{
    if (!isWeb()) throw Error("Open a Web wallpaper first");
}

QJsonObject Wallpaper::webCheck() const
{
    requireWeb();
    return web::check(current.assets,current.entry);
}

QJsonObject Wallpaper::webFiles() const
{
    requireWeb();
    auto result=web::files(current.assets);
    result.insert("entry",current.entry);
    result.insert("omitted",omitted);
    result.insert("preview",coverPath());
    return result;
}

QJsonObject Wallpaper::webPage(const QString &path,int start,int length,bool alignStart) const
{
    requireWeb();
    return web::page(current.assets,path,start,length,alignStart);
}

void Wallpaper::editWeb(const QString &path,const QString &expectedHash,int start,int length,const QString &text)
{
    requireWeb();
    if (web::language(path).isEmpty()) throw Error("Select a text resource");
    const auto &bytes=web::asset(current.assets,path,expectedHash);
    auto state=current;
    state.assets.insert(path,web::edit(bytes,start,length,text));
    commit(std::move(state),"Edit "+path);
}

void Wallpaper::addWeb(const QString &path,const QByteArray &bytes,const QString &replacing)
{
    requireWeb();
    const auto name=web::checkedPath(path);
    if (!replacing.isEmpty()) web::asset(current.assets,name,replacing);
    else if (current.assets.contains(name)) throw Error("Web asset already exists");
    auto state=current;
    if (name==coverPath()) {
        if (bytes.size()>MaxCover) throw Error("Wallpaper cover exceeds 32 MiB");
        decodeCover(bytes,name);
        state.coverError.clear();
    }
    state.assets.insert(name,bytes);
    commit(std::move(state),"Import "+name);
}

void Wallpaper::removeWeb(const QString &path,const QString &expectedHash)
{
    requireWeb();
    web::asset(current.assets,path,expectedHash);
    if (path==current.entry || path==coverPath())
        throw Error("Change the entry or remove the project cover before deleting this file");
    auto state=current;
    state.assets.remove(path);
    commit(std::move(state),"Remove "+path);
}

void Wallpaper::setEntry(const QString &path)
{
    requireWeb();
    if (web::language(path)!="html" || !current.assets.contains(path))
        throw Error("Choose an HTML file in this project");
    if (path==current.entry) return;
    auto state=current;
    state.entry=path;
    setField(state.descriptor,{"file"},path);
    commit(std::move(state),"Change Web entry");
}

QJsonObject Wallpaper::metadata() const { return json::object(current.descriptor,descriptor); }

QJsonObject Wallpaper::controls() const
{
    return metadata().value("general").toObject().value("properties").toObject();
}

QString Wallpaper::coverPath() const
{
    const auto value=metadata().value("preview");
    if (value.isUndefined() || (value.isString() && value.toString().isEmpty())) return {};
    return relative(value);
}

QImage Wallpaper::cover() const
{
    const auto name=coverPath();
    return decodeCover(current.assets.value(name),name);
}

QJsonObject Wallpaper::status() const
{
    const auto meta=metadata();
    const auto path=coverPath();
    QJsonObject result{{"type",isWeb() ? "web" : "video"},{"file",current.entry},{"preview",path},
                       {"title",meta.value("title").toString()},{"description",meta.value("description").toString()},
                       {"tags",meta.value("tags").toArray()},{"properties",controls()},
                       {"revision",qint64(revision)},{"dirty",dirty()},{"canUndo",history.canUndo()},
                       {"canRedo",history.canRedo()},{"undoCount",history.index()},
                       {"redoCount",history.count()-history.index()}};
    if (!current.coverError.isEmpty()) result.insert("previewError",current.coverError);
    if (isWeb()) {
        result.insert("resources",current.assets.size());
        result.insert("omitted",omitted);
        return result;
    }
    const auto &clip=current.selection;
    result.insert("video",current.video->info());
    result.insert("source",current.source->info());
    result.insert("range",QJsonObject{{"inMs",clip.inMs},{"outMs",clip.outMs},{"audioTrack",clip.audioTrack}});
    return result;
}

void Wallpaper::commit(State state,const QString &label)
{
    if (state.descriptor==current.descriptor && state.source==current.source && state.video==current.video &&
        state.assets==current.assets && state.selection==current.selection) return;
    if (isWeb()) web::validate(state.assets);
    if (state.descriptor!=current.descriptor) json::uniqueObject(state.descriptor,descriptor);
    history.push(new Edit(*this,std::move(state),label));
}

void Wallpaper::update(const QJsonObject &fields)
{
    if (fields.isEmpty()) throw Error("Supply wallpaper fields to change");
    auto state=current;
    for (auto i=fields.begin();i!=fields.end();++i) {
        const auto &name=i.key();
        const auto value=i.value();
        if (name=="values") {
            const auto values=value.toObject();
            if (values.size()>128) throw Error("Too many property changes in one edit");
            const auto changed=scene::changedControls(controls(),values);
            for (const auto &key : values.keys())
                setField(state.descriptor,{"general","properties",key,"value"},
                         changed.value(key).toObject().value("value"));
        } else if (name=="title") setField(state.descriptor,{name},titleText(value));
        else if (name=="description") {
            if (!value.isString() || value.toString().size()>65536 || value.toString().contains(QChar::Null))
                throw Error("Invalid project description");
            setField(state.descriptor,{name},value);
        } else if (name=="tags") {
            if (!value.isArray() || value.toArray().size()>128) throw Error("Invalid wallpaper tags");
            QSet<QString> used;
            for (const auto &tag : value.toArray()) {
                const auto text=titleText(tag);
                if (text!=tag.toString() || text.size()>128 || used.contains(text.toCaseFolded()))
                    throw Error("Invalid or duplicate wallpaper tag");
                used.insert(text.toCaseFolded());
            }
            setField(state.descriptor,{name},value);
        } else throw Error("Unknown wallpaper field: "+name);
    }
    commit(std::move(state),"Wallpaper properties");
}

void Wallpaper::replaceCover(const QString &path)
{
    const auto bytes=load(path,MaxCover);
    decodeCover(bytes,path);
    const auto ext=QFileInfo(path).suffix().toLower();
    const auto previous=coverPath();
    auto state=current;
    const auto target=!previous.isEmpty() && QFileInfo(previous).suffix().toLower()==ext ?
                      previous : "preview."+ext;
    if (previous!=target && state.assets.contains(target)) throw Error("Preview file already in use");
    state.coverError.clear();
    if (!isWeb()) state.assets.remove(previous);
    state.assets.insert(target,bytes);
    if (!isWeb()) pkg::checkRelativePaths(state.assets.keys()+QStringList{descriptor,current.entry});
    setField(state.descriptor,{"preview"},target);
    commit(std::move(state),"Replace preview image");
}

void Wallpaper::removeCover()
{
    auto state=current;
    state.coverError.clear();
    if (!isWeb()) state.assets.remove(coverPath());
    setField(state.descriptor,{"preview"},QJsonValue::Undefined);
    commit(std::move(state),"Remove preview image");
}

void Wallpaper::checkVideo() const
{
    if (!current.video) throw Error("Open a Video project first");
}

void Wallpaper::replaceVideo(const QString &path)
{
    checkVideo();
    auto state=current;
    auto movie=Movie::read(path);
    if (movie->digest==state.source->digest) movie=state.source;
    state.source=state.video=movie;
    state.selection=movie->full();
    commit(std::move(state),"Replace MP4");
}

void Wallpaper::trim(Range range,const Movie::Progress &progress)
{
    checkVideo();
    if (current.selection==range) return;
    auto state=current;
    state.video=range==state.source->full() ? state.source : state.source->cut(range,progress);
    state.selection=range;
    commit(std::move(state),"Trim video");
}

QImage Wallpaper::frame(int timeMs,bool source,int *seekMs) const
{
    checkVideo();
    return (source ? current.source : current.video)->frame(timeMs,seekMs);
}

void Wallpaper::undo()
{
    if (!history.canUndo()) throw Error("No wallpaper edit to undo");
    history.undo();
}

void Wallpaper::redo()
{
    if (!history.canRedo()) throw Error("No wallpaper edit to redo");
    history.redo();
}

QJsonObject Wallpaper::publish(const QString &directory) const
{
    const auto coverName=coverPath();
    if (!current.coverError.isEmpty()) throw Error(current.coverError);
    if (!coverName.isEmpty()) cover();
    QStringList removed;
    const auto normalized=forExport(current.descriptor,removed);
    auto names=current.assets.keys()+QStringList{descriptor};
    if (!isWeb()) names.append(current.entry);
    pkg::checkRelativePaths(names);
    pkg::publishDirectory(directory,originalDirectory,[&](const QDir &root) {
        auto ensureFolder=[&](const QString &file) {
            const auto parent=QFileInfo(root.filePath(file)).absolutePath();
            if (!QDir().mkpath(parent)) throw Error("Cannot create wallpaper asset folder");
            pkg::checkInputDirectory(parent);
        };
        for (auto i=current.assets.cbegin();i!=current.assets.cend();++i) {
            ensureFolder(i.key());
            pkg::writeNewFile(root.filePath(i.key()),i.value());
        }
        if (!isWeb()) {
            ensureFolder(current.entry);
            pkg::writeNewStream(root.filePath(current.entry),[&](QIODevice &out){current.video->write(out);});
        }
        pkg::writeNewFile(root.filePath(descriptor),normalized);
    });
    if (isWeb()) return {{"type","web"},{"file",current.entry},{"files",names.size()},{"omitted",omitted},
                          {"detached",QJsonArray::fromStringList(removed)}};
    return {{"type","video"},{"file",current.entry},{"files",names.size()},
            {"detached",QJsonArray::fromStringList(removed)},{"video",current.video->info()}};
}

QJsonObject Wallpaper::saveAs(const QString &directory)
{
    auto result=publish(directory);
    history.setClean();
    return result;
}

void Wallpaper::previewProject(const QString &directory) const
{
    if (isWeb() && webCheck()["blocked"].toInt())
        throw Error("Local Web references escape this project or contain invalid paths");
    publish(directory);
}
} // namespace wpe::project
