// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "wallpaper.h"
#include "web.h"
#include "scene/journal.h"
#include "scene/jsonedit.h"
#include "texture/texture.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

namespace wpe::project {
namespace {
using pkg::Error;
using Store=scene::Recovery;
using Entry=scene::journal::Entry;
using Obj=QJsonObject;
const QByteArray magic="WPE loose media 1\n";
const QString descriptor="project.json";

void ensure(bool ok,const QString &error)
{
    if (!ok) throw Error(error);
}

void put(QIODevice &out,const QByteArray &data)
{
    ensure(out.write(data)==data.size(),"Incomplete wallpaper backup");
}

using Writer=std::function<void(QIODevice &)>;
Writer media(const Movie::Ptr &movie,pkg::Archive::Snapshot &snapshot)
{
    const auto &payload=movie->input.payload;
    snapshot.keepAlive.append(payload.file);
    snapshot.bytes+=payload.length;
    return movie->writer();
}

class Stream {
public:
    Stream(const QString &path,const Entry &entry) : file(path)
    {
        pkg::openAssetInput(file);
        ensure(file.size()==entry.assets.bytes,"Incomplete wallpaper media");
        const auto header=file.read(magic.size());
        ensure(header==magic,"Invalid wallpaper media format");
        hash.addData(header);
    }
    void extract(const QString &dest,qint64 length,qint64 limit)
    {
        ensure(length>=0 && length<=limit && length<=file.size()-file.pos(),"Invalid wallpaper resource length");
        const auto parent=QFileInfo(dest).absolutePath();
        ensure(QDir().mkpath(parent),"Cannot create private restoration directory");
        pkg::checkInputDirectory(parent);
        pkg::writeNewStream(dest,[&](QIODevice &out) {
            for (qint64 left=length;left;) {
                const auto chunk=file.read(qMin<qint64>(left,4*1024*1024));
                ensure(!chunk.isEmpty(),"Incomplete wallpaper resource");
                hash.addData(chunk);
                put(out,chunk);
                left-=chunk.size();
            }
        });
    }
    void finish(const Entry &entry)
    {
        ensure(file.pos()==entry.assets.bytes && file.atEnd() && hash.result()==entry.assets.hash,
               "Wallpaper media checksum mismatch");
    }
private:
    QFile file;
    QCryptographicHash hash{QCryptographicHash::Sha256};
};

// Only validated local relative paths from the self-contained record are
// materialized. The old source path never grants access to a host file.
void unpack(const Entry &entry,const QString &payload,const Obj &manifest,const QDir &project,
            const QString &original,bool webProject)
{
    const auto rows=manifest.value("resources").toArray();
    ensure(manifest.value("resources").isArray() && rows.size()<=(webProject ? web::MaxFiles : 1),
           "Invalid wallpaper backup index");
    QStringList paths{descriptor};
    const auto landing=manifest.value("file").toString();
    if (!webProject) paths.append(landing);
    qint64 reserved=0;
    for (const auto &v : rows) {
        const auto item=v.toObject();
        const auto path=item.value("path").toString();
        const auto size=item.value("bytes").toInteger(-1);
        ensure(!path.contains('\\') && size>=0 && size<=web::MaxBytes-reserved,"Invalid wallpaper resource index");
        if (webProject) web::checkedPath(path);
        reserved+=size;
        paths.append(path);
    }
    pkg::checkRelativePaths(paths);
    Stream stream(payload,entry);
    for (const auto &v : rows) {
        const auto item=v.toObject();
        stream.extract(project.filePath(item.value("path").toString()),item.value("bytes").toInteger(),
                       webProject ? web::MaxBytes : 32*1024*1024);
    }
    if (!webProject) {
        const auto movie=manifest.value("video").toObject();
        stream.extract(project.filePath(landing),movie.value("bytes").toInteger(-1),texture::MaxMovie);
        if (manifest.contains("original"))
            stream.extract(original,manifest.value("original").toObject().value("bytes").toInteger(-1),texture::MaxMovie);
    }
    stream.finish(entry);
}
} // namespace

void Wallpaper::attach(scene::Recovery &store,const QString &input)
{
    ensure(store.kind()==(isWeb() ? Store::Kind::Web : Store::Kind::Video),"Wrong standalone recovery store");
    Store::Binding model;
    model.owner=&history;
    model.dirty=[this]{return dirty();};
    model.stamp=[this]{return revision;};
    model.version=[this]{return mediaRevision;};
    model.capture=[this](Entry &entry,pkg::Archive::Snapshot &snapshot,bool reused) {
        const auto title=metadata().value("title").toString().left(1024);
        if (!title.isEmpty()) entry.header.insert("title",title);
        entry.header.insert("objects",current.assets.size()+int(!isWeb()));
        QJsonArray rows;
        snapshot.bytes=magic.size();
        for (auto it=current.assets.cbegin();it!=current.assets.cend();++it) {
            rows.append(Obj{{"path",it.key()},{"bytes",it->size()}});
            snapshot.bytes+=it->size();
        }
        Obj record{{"format",1},{"file",current.entry},{"resources",rows},{"omitted",omitted}};
        Writer movie,original;
        if (!isWeb()) {
            const auto range=current.selection;
            record.insert("video",current.video->info());
            record.insert("selection",Obj{{"in",range.inMs},{"out",range.outMs},{"audio",range.audioTrack}});
            if (!reused) movie=media(current.video,snapshot);
            if (current.source!=current.video) {
                record.insert("original",current.source->info());
                if (!reused) original=media(current.source,snapshot);
            }
        }
        entry.image={QJsonDocument(record).toJson(QJsonDocument::Compact),current.descriptor,"{}",originalDirectory,{}};
        if (reused) return;
        snapshot.write=[files=current.assets,movie,original](QIODevice &out) {
            put(out,magic);
            for (const auto &bytes : files) put(out,bytes);
            if (movie) movie(out);
            if (original) original(out);
        };
    };
    const QString source=input.isEmpty() ? QString() : QFileInfo(input).absoluteFilePath();
    store.bind(std::move(model),metadata().value("title").toString(),source);
}

std::unique_ptr<Wallpaper> Wallpaper::restore(scene::Recovery &store,const QString &key)
{
    ensure(store.kind()!=Store::Kind::Scene,"Select the Video or Web store");
    const bool webProject=store.kind()==Store::Kind::Web;
    std::unique_ptr<Wallpaper> result;
    store.read(key,[&](const Entry &entry,const QString &payload) {
        const auto manifest=scene::json::uniqueObject(entry.image.scene,"standalone recovery index");
        ensure(manifest.value("format")==1 && !entry.image.project.isEmpty(),"Expected a standalone checkpoint");
        const int skipped=manifest.value("omitted").toInt(-1);
        ensure(skipped>=0 && skipped<=web::MaxFiles*2,"Invalid skipped resource count");
        QTemporaryDir temp;
        ensure(temp.isValid(),"Could not allocate a private recovery directory");
        QDir project(temp.filePath("current"));
        const auto original=temp.filePath("source.mp4");
        // Validate the checksum before handing the private staging tree to
        // the usual image, video and project readers.
        unpack(entry,payload,manifest,project,original,webProject);
        pkg::writeNewFile(project.filePath(descriptor),entry.image.project);
        result=std::make_unique<Wallpaper>(project.path(),webProject ? "web" : "video");
        auto &state=result->current;
        const auto rows=manifest.value("resources").toArray();
        ensure(manifest.value("file")==state.entry && state.assets.size()==rows.size() && !result->omitted,
               "Different resources after wallpaper recovery");
        for (const auto &v : rows) {
            const auto row=v.toObject();
            const auto it=state.assets.constFind(row.value("path").toString());
            ensure(it!=state.assets.cend() && it->size()==row.value("bytes").toInteger(-1),
                   "Recovered wallpaper resource mismatch");
        }
        if (!webProject) {
            ensure(state.video->info()==manifest.value("video").toObject(),"Recovered video changed");
            const auto clip=manifest.value("selection").toObject();
            const Range range{clip.value("in").toInt(-1),clip.value("out").toInt(-1),clip.value("audio").toInt(-3)};
            if (manifest.contains("original")) {
                state.source=Movie::read(original);
                ensure(state.source->info()==manifest.value("original").toObject(),"Recovered source changed");
                state.source->validateOutput(*state.video,range);
            } else ensure(range==state.source->full(),"Missing video source in backup");
            state.selection=range;
        }
        result->omitted=skipped;
        result->originalDirectory=entry.image.inputDirectory.isEmpty() ? QString() :
                                      scene::journal::protectedPath(entry.image.inputDirectory);
        result->history.resetClean();
    });
    return result;
}

QJsonObject Wallpaper::verify(scene::Recovery &store,const QString &key)
{
    const auto w=restore(store,key);
    Obj result{{"verified",true},{"document",w->status()},
               {"resources",w->current.assets.size()+int(!w->isWeb())}};
    if (w->isWeb()) {
        auto graph=w->webCheck();
        graph.remove("links");
        graph.remove("issues");
        graph.remove("notStaticallyLinked");
        result.insert("references",graph);
    }
    return result;
}
} // namespace wpe::project
