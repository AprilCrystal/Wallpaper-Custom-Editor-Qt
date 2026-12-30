// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "recovery.h"
#include "assets.h"
#include "journal.h"
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QPointer>
#include <future>
#include <utility>

namespace wpe::scene {
using pkg::Error;
namespace {
QString local(const QString &path) { return journal::localPath(QFileInfo(path).absoluteFilePath()); }

QByteArray jsonBytes(const QJsonObject &obj)
{
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}
} // namespace

struct Recovery::Impl {
    explicit Impl(Resolve resolver) : resolve(resolver ? std::move(resolver) : local) {}
    Resolve resolve;
    QString root,session,title,source,origin,metadata;
    QString failure,historyError,latest;
    int interval=0;
    Kind kind=Kind::Scene;
    Binding model;
    journal::Lock lock;
    journal::Assets cache;
    QList<QString> automatic;
    std::optional<quint64> saved;
    QElapsedTimer timer;
    // Only the owner holds temporary-file references. The writer receives
    // paths plus identity checks and independent read handles.
    QList<std::shared_ptr<QTemporaryFile>> pins;
    std::future<journal::Entry> job;

    void check() const
    {
        if (root.isEmpty()) throw Error("Configure a recovery directory first");
        pkg::checkInputDirectory(root);
    }
    journal::Lock access(const QString &key) const
    {
        check();
        const auto id=journal::sessionOf(key);
        if (id==session && lock) return {};
        auto other=journal::acquire(root,id);
        if (!other) throw Error("Recovery session in use by another editor");
        return other;
    }
    bool pending() const
    {
        return model.owner && model.dirty() && (!saved || *saved!=model.stamp());
    }
    void trim(int keep)
    {
        while (automatic.size()>keep) {
            const auto key=automatic.first();
            journal::erase(root,key);
            automatic.removeFirst();
            if (latest==key) latest.clear();
        }
    }
    void clearAutomatic()
    {
        if (automatic.isEmpty()) return;
        trim(0);
        cache={};
        saved.reset();
    }
    QJsonObject accept(const journal::Entry &entry)
    {
        cache=entry.assets;
        latest=entry.key();
        saved=quint64(entry.header.value("stamp").toInteger());
        failure.clear();
        if (entry.header.value("automatic").toBool()) {
            automatic.append(latest);
            trim(2);
        }
        return {{"key",latest},{"assetBytes",cache.bytes},{"reused",entry.header.value("reused")},
                {"assetSha256",entry.header.value("assetSha256")},{"stamp",qint64(*saved)}};
    }
    void collect()
    {
        if (!job.valid()) return;
        try { accept(job.get()); }
        catch (const std::exception &e) { failure=QString::fromUtf8(e.what()); }
        pins.clear();
    }
    QJsonObject snapshot(bool automaticSave)
    {
        check();
        if (!model.owner) throw Error("Open a document before creating a recovery point");
        if (session.isEmpty()) session=journal::startSession(root,lock);
        const auto version=model.version();
        const bool reused=journal::reusable(root,session,cache,version);
        journal::Entry entry;
        entry.header={{"key",session+"-"+journal::token()},{"utcMs",QDateTime::currentMSecsSinceEpoch()},
                      {"stamp",qint64(model.stamp())},{"store",Recovery::folder(kind)},
                      {"title",title},{"source",source},{"sourceStamp",origin},
                      {"automatic",automaticSave},{"reused",reused}};
        if (!metadata.isEmpty()) entry.header.insert("metadata",metadata);
        pkg::Archive::Snapshot data;
        model.capture(entry,data,reused);
        if (reused) entry.assets=cache;
        else {
            if (!data.write || data.bytes<16) throw Error("Invalid recovery payload");
            entry.assets={journal::token(),{},version,data.bytes,0};
        }
        if (!automaticSave) return accept(journal::write(root,std::move(entry),data.write));
        auto write=[path=root,entry=std::move(entry),writer=std::move(data.write)]() mutable {
            return journal::write(path,std::move(entry),writer);
        };
        job=std::async(std::launch::async,std::move(write));
        pins=std::move(data.keepAlive);
        return {};
    }
};

Recovery::Recovery(Resolve resolver,Kind kind) : d(std::make_unique<Impl>(std::move(resolver))) {d->kind=kind;}
Recovery::Kind Recovery::kind() const { return d->kind; }

QString Recovery::folder(Kind kind)
{
    if (kind==Kind::Video) return QStringLiteral(".wpe-video-v1");
    if (kind==Kind::Web) return QStringLiteral(".wpe-web-v1");
    return QStringLiteral(".wpe-local-v1");
}
Recovery::~Recovery() { finish(); }

bool Recovery::configured() const { return !d->root.isEmpty(); }
bool Recovery::polling() const { return d->interval>0 || d->job.valid(); }

void Recovery::configure(const QString &directory,int seconds)
{
    if (seconds!=0 && (seconds<5 || seconds>3600)) throw Error("Use 0 or an interval of 5 to 3600 seconds");
    if (directory.isEmpty()) throw Error("Specify a local directory");
    const auto root=journal::makeRoot(local(directory),kind());
    if (configured() && d->root!=root) {
        auto model=d->model;
        const auto title=d->title,source=d->source,project=d->metadata;
        finish();
        d->root=root;
        if (model.owner) bind(std::move(model),title,source,project);
    }
    d->root=root;
    d->interval=seconds;
    d->timer.invalidate();
}

void Recovery::attach(Document &document,const QString &title,const QString &source,const QString &project)
{
    if (kind()!=Kind::Scene) throw Error("Select the Scene recovery store");
    Binding provider;
    provider.owner=&document;
    provider.dirty=[&document]{return document.dirty();};
    provider.stamp=[&document]{return document.editStamp();};
    provider.version=[&document]{return document.assetVersion();};
    provider.capture=[&document](journal::Entry &entry,pkg::Archive::Snapshot &data,bool reused) {
        entry.header.insert("objects",document.m_nodes.size());
        entry.image={document.m_raw,document.m_project ? jsonBytes(*document.m_project) : QByteArray{},
                     jsonBytes(document.m_originalControls),document.m_inputDirectory,document.m_newTitle};
        if (!reused) data=document.assets().snapshot(document.m_raw.size());
    };
    bind(std::move(provider),title,source,project);
}

void Recovery::bind(Binding binding,const QString &title,const QString &source,const QString &project)
{
    if (!binding.owner || !binding.dirty || !binding.stamp || !binding.version || !binding.capture)
        throw Error("Invalid document binding");
    finish(true);
    d->model=std::move(binding);
    d->title=title.left(1024);
    if (d->title.isEmpty()) d->title="WPE";
    if (!source.isEmpty()) {
        try {
            d->source=local(source);
            if (!project.isEmpty()) d->metadata=local(project);
            d->origin=journal::sourceStamp(d->source,d->metadata);
            if (configured()) remember(d->source,d->metadata);
        } catch (const Error &e) { d->historyError=QString::fromUtf8(e.what()); }
    }
}

void Recovery::finish(bool discardAutomatic)
{
    d->collect();
    try {
        if (discardAutomatic || (d->model.owner && !d->model.dirty())) d->clearAutomatic();
        if (!d->session.isEmpty()) journal::tidy(d->root,d->session,d->lock);
    } catch (const Error &e) { d->failure=QString::fromUtf8(e.what()); }
    d->lock.reset();
    d->session.clear();
    d->automatic.clear();
    d->cache={};
    d->saved.reset();
    d->latest.clear();
    d->timer.invalidate();
    d->model={};
    d->source.clear();
    d->metadata.clear();
    d->origin.clear();
    d->title.clear();
    d->historyError.clear();
}

void Recovery::poll()
{
    if (d->job.valid()) {
        if (d->job.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
        d->collect();
    }
    if (!configured() || !d->model.owner) return;
    try {
        if (!d->model.dirty()) d->clearAutomatic();
        if (!d->interval || !d->pending()) {
            d->timer.invalidate();
            return;
        }
        if (!d->timer.isValid()) d->timer.start();
        // Continuous editing must not postpone autosave indefinitely.
        if (!d->timer.hasExpired(d->interval*1000)) return;
        d->timer.invalidate();
        d->snapshot(true);
    } catch (const std::exception &e) {
        d->failure=QString::fromUtf8(e.what());
        d->timer.invalidate();
    }
}

QJsonObject Recovery::status() const
{
    return {{"configured",configured()},{"intervalSeconds",d->interval},{"saving",d->job.valid()},
            {"pending",d->pending()},{"lastKey",d->latest},{"error",d->failure},{"recentError",d->historyError}};
}

QJsonObject Recovery::save()
{
    d->collect();
    d->timer.invalidate();
    try { return d->snapshot(false); }
    catch (const std::exception &e) {
        d->failure=QString::fromUtf8(e.what());
        throw Error(d->failure);
    }
}

QJsonArray Recovery::list() const
{
    d->check();
    return journal::list(d->root,d->session,d->resolve);
}

void Recovery::read(const QString &key,const Reader &reader)
{
    d->collect();
    auto other=d->access(key);
    const auto e=journal::read(d->root,key);
    if (e.header.value("store").toString(folder(Kind::Scene))!=folder(kind()))
        throw Error("Recovery point belongs to another project type");
    reader(e,journal::payload(d->root,journal::sessionOf(key),e.assets.id));
}

std::unique_ptr<Document> Recovery::restore(const QString &key,QString *label)
{
    if (kind()!=Kind::Scene) throw Error("Select the Scene recovery store");
    std::unique_ptr<Document> doc;
    read(key,[&](const journal::Entry &e,const QString &data) {
        auto workspace=std::make_unique<QTemporaryDir>();
        if (!workspace->isValid()) throw Error(workspace->errorString());
        const auto package=workspace->filePath("scene.pkg");
        pkg::Archive::restoreSnapshot(data,e.assets.bytes,e.assets.hash,e.image.scene,package);
        if (!e.image.project.isEmpty())
            pkg::writeNewFile(workspace->filePath("project.json"),e.image.project);
        doc=std::make_unique<Document>(package);
        doc->m_workspace=std::move(workspace);
        doc->m_originalControls=json::object(e.image.controls,"original controls");
        if (!e.image.inputDirectory.isEmpty()) doc->m_inputDirectory=journal::protectedPath(e.image.inputDirectory);
        doc->m_newTitle=e.image.newTitle;
        doc->m_history.resetClean();
        if (label) *label=e.header.value("title").toString();
    });
    return doc;
}

QJsonObject Recovery::verify(const QString &key,const QString &assetRoot)
{
    auto doc=restore(key);
    const auto report=AssetCatalog(*doc,assetRoot).check();
    return {{"verified",true},{"document",doc->status()},{"resources",doc->assets().entries().size()-1},
            {"missingAssets",report.value("missingAssets")},{"parseErrors",report.value("parseErrors")},
            {"resolutionCounts",report.value("resolutionCounts")},{"rigCheck",report.value("rigCheck")},
            {"particleCheck",report.value("particleCheck")}};
}

void Recovery::remove(const QString &key)
{
    d->collect();
    auto other=d->access(key);
    journal::erase(d->root,key);
    if (other) {
        journal::tidy(d->root,journal::sessionOf(key),other);
    } else {
        d->automatic.removeAll(key);
        if (key==d->latest) {
            d->latest.clear();
            d->saved.reset();
        }
    }
}

void Recovery::remember(const QString &path,const QString &project)
{
    d->check();
    const auto name=local(d->resolve(local(path)));
    const auto metadata=project.isEmpty() ? QString() : local(d->resolve(local(project)));
    if (journal::sourceStamp(name,metadata).isEmpty()) throw Error("Recent project unavailable");
    journal::changeRecent(d->root,name,{},metadata);
    d->historyError.clear();
}

QJsonArray Recovery::recent() const
{
    d->check();
    return journal::recent(d->root,d->resolve);
}

QString Recovery::recentPath(const QString &key) const
{
    return recentProject(key).value("path").toString();
}

QJsonObject Recovery::recentProject(const QString &key) const
{
    for (const auto &v : recent()) {
        const auto item=v.toObject();
        if (item.value("key")==key && item.value("available").toBool())
            return item;
    }
    throw Error("Recent project unavailable or outside permitted roots");
}

void Recovery::noteSaved(const QString &path)
{
    if (!configured()) return;
    // A successful save must not be reported as failed if the recent list
    // is busy or read-only. Surface the history error independently.
    try { remember(path); }
    catch (const Error &e) { d->historyError=QString::fromUtf8(e.what()); }
    poll();
}

void Recovery::forget(const QString &key)
{
    d->check();
    journal::changeRecent(d->root,{},key);
    d->historyError.clear();
}
} // namespace wpe::scene
