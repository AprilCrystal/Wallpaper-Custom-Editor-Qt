// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "journal.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStorageInfo>
#include <QUuid>
#include <algorithm>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace wpe::scene::journal {
namespace {
using Hash=QCryptographicHash;
constexpr qint64 MaxPart=32*1024*1024, MaxLine=64*1024;
const QString Format="WPE checkpoint 1";
const QString Recent="WPE recent 1";

void ensure(bool ok,const QString &message)
{
    if (!ok) throw pkg::Error(message);
}

bool valid(const QString &v)
{
    static const QRegularExpression rx(R"(\A[a-f0-9]{32}\z)");
    return rx.match(v).hasMatch();
}

QString digest(const QByteArray &data)
{
    return QString::fromLatin1(Hash::hash(data,Hash::Sha256).toHex());
}

void checkExisting(const QString &name)
{
    QFile f(name);
    pkg::openAssetInput(f); // also rejects multiple hard links
}

void absent(const QString &name)
{
    const QFileInfo file(name);
    pkg::checkInputDirectory(file.absolutePath());
    ensure(!file.exists() && !file.isSymLink() && !file.isJunction(),"Recovery file already exists");
}

void atomic(const QString &name,const std::function<void(QIODevice &)> &fn)
{
    QSaveFile out(name);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly)) throw pkg::Error(out.errorString());
    fn(out);
    if (!out.commit()) throw pkg::Error(out.errorString());
}

void put(QIODevice &out,const QByteArray &data)
{
    if (out.write(data)!=data.size()) throw pkg::Error("Cannot write recovery files: "+out.errorString());
}

void space(const QString &dir,qint64 bytes)
{
    QStorageInfo storage(dir);
    if (!storage.isValid() || !storage.isReady()) return; // commit still checks actual I/O
    checkCapacity(storage.isReadOnly(),storage.bytesAvailable(),bytes);
}

Lock lockAt(const QString &name)
{
    pkg::checkInputDirectory(QFileInfo(name).absolutePath());
    const QFileInfo file(name);
    if (file.exists() || file.isSymLink() || file.isJunction()) checkExisting(name);
    auto lock=std::make_unique<QLockFile>(name);
    lock->setStaleLockTime(0);
    if (lock->tryLock(0)) return lock;
    if (lock->error()==QLockFile::LockFailedError) return {};
    throw pkg::Error("Cannot lock recovery directory");
}

QString folder(const QString &root,const QString &session)
{
    ensure(!root.isEmpty() && valid(session),"Invalid recovery session");
    const auto dir=QDir(root).filePath(session);
    pkg::checkInputDirectory(dir);
    QFile marker(dir+"/session");
    pkg::openAssetInput(marker);
    ensure(marker.read(128)=="WPE 1 "+session.toLatin1(),"Unrecognized recovery session");
    return dir;
}

QString record(const QString &root,const QString &key)
{
    return folder(root,sessionOf(key))+"/"+key.right(32)+".wpe";
}

// Hash every byte sent to the file, including the PKG index and copied media.
class Sink final : public QIODevice {
public:
    explicit Sink(QIODevice &out) : device(out) { open(WriteOnly|Unbuffered); }
    Hash hash{Hash::Sha256};
    qint64 count=0;
    bool isSequential() const override { return true; }
private:
    qint64 readData(char *,qint64) override { return -1; }
    qint64 writeData(const char *data,qint64 n) override
    {
        const auto written=device.write(data,n);
        if (written>0) {
            hash.addData(QByteArrayView(data,written));
            count+=written;
        }
        return written;
    }
    QIODevice &device;
};

QStringList checkpoints(const QString &dir)
{
    QStringList result;
    for (const auto &name : QDir(dir).entryList({"*.wpe"},QDir::Files|QDir::Hidden|QDir::System)) {
        if (name.endsWith(".wpe") && valid(name.chopped(4))) result.append(name.chopped(4));
    }
    return result;
}

QByteArray headerBytes(const QJsonObject &metadata)
{
    auto text=QJsonDocument(metadata).toJson(QJsonDocument::Compact)+'\n';
    ensure(text.size()<MaxLine,"Recovery header too large");
    return text;
}

Entry load(const QString &root,const QString &key,bool body)
{
    Entry e;
    QFile file(record(root,key));
    pkg::openAssetInput(file);
    const auto raw=file.readLine(MaxLine);
    ensure(raw.endsWith('\n') && raw.size()<MaxLine,"Incomplete recovery header");
    e.header=json::object(raw,"recovery header");
    const auto &h=e.header;
    ensure(h.value("format")==Format && h.value("key")==key && h.value("automatic").isBool() &&
           h.value("utcMs").toInteger()>0 && h.value("title").isString(),"Invalid recovery record");
    e.assets.id=h.value("asset").toString();
    e.assets.bytes=h.value("assetBytes").toInteger();
    const auto hex=h.value("assetSha256").toString().toLatin1();
    e.assets.hash=QByteArray::fromHex(hex);
    ensure(valid(e.assets.id) && e.assets.bytes>=16 && e.assets.bytes<=0x100000000LL+16*1024*1024 &&
           e.assets.hash.size()==32 && e.assets.hash.toHex()==hex,"Invalid recovery asset header");
    const auto n=h.value("sceneBytes").toInteger(-1),p=h.value("projectBytes").toInteger(-1);
    const auto c=h.value("baselineBytes").toInteger(-1);
    ensure(n>0 && n<=MaxPart && p>=0 && p<=MaxPart && c>=2 && c<=MaxPart &&
           file.size()==raw.size()+n+p+c+32,"Invalid recovery document size");
    if (!body) return e;
    e.image.scene=file.read(n);
    e.image.project=file.read(p);
    e.image.controls=file.read(c);
    Hash hash(Hash::Sha256);
    for (const auto *block : {&raw,&std::as_const(e.image.scene),&std::as_const(e.image.project),&std::as_const(e.image.controls)})
        hash.addData(*block);
    ensure(file.read(32)==hash.result() && file.atEnd(),"Recovery document checksum mismatch");
    e.image.inputDirectory=h.value("protected").toString();
    e.image.newTitle=h.value("newTitle").toString();
    return e;
}

QJsonObject summary(const Entry &entry,const Recovery::Resolve &resolve)
{
    const auto &h=entry.header;
    QJsonObject row;
    for (auto name : {"key","title","utcMs","automatic","assetBytes","sceneBytes","projectBytes","objects","stamp"})
        row.insert(name,h.value(name));
    const auto source=h.value("source").toString();
    if (source.isEmpty()) row.insert("sourceState","detached");
    else {
        QString state="unavailable";
        try {
            const auto path=localPath(resolve(localPath(source)));
            row.insert("source",path);
            QString metadata;
            if (h.contains("metadata")) {
                metadata=localPath(resolve(localPath(h.value("metadata").toString())));
                row.insert("project",metadata);
            }
            const auto mark=sourceStamp(path,metadata);
            if (!mark.isEmpty()) state=mark==h.value("sourceStamp") ? "sameInfo" : "changed";
        } catch (const pkg::Error &) {} // current host may deny access to the original
        row.insert("sourceState",state);
    }
    return row;
}

QString inputOf(const QJsonValue &v)
{
    return v.isString() ? v.toString() : v.toObject().value("path").toString();
}

QJsonArray readRecent(const QString &root)
{
    pkg::checkInputDirectory(root);
    QFile file(root+"/recent.json");
    const QFileInfo info(file);
    if (!info.exists() && !info.isSymLink() && !info.isJunction()) return {};
    pkg::openAssetInput(file);
    ensure(file.size()<=1024*1024,"Recent project list too large");
    const auto obj=json::object(file.readAll(),"recent projects");
    const auto paths=obj.value("paths").toArray();
    ensure(obj.value("format")==Recent && obj.value("paths").isArray() && paths.size()<=20,
           "Invalid recent project list");
    for (const auto &v : paths) {
        const auto path=inputOf(v),meta=v.toObject().value("project").toString();
        ensure(!path.isEmpty() && path.size()<=8192 && !path.contains(QChar::Null) &&
               (v.isString() || (!meta.isEmpty() && meta.size()<=8192 && !meta.contains(QChar::Null))),
               "Invalid recent project");
    }
    return paths;
}

QString recentKey(const QJsonValue &value)
{
    auto path=inputOf(value);
    if (value.isObject()) path+=QChar(QChar::Null)+value.toObject().value("project").toString();
#ifdef Q_OS_WIN
    path=path.toCaseFolded();
#endif
    return digest(path.toUtf8()).left(32);
}
} // namespace

void checkCapacity(bool readOnly,qint64 available,qint64 required)
{
    constexpr qint64 reserve=1024*1024;
    ensure(!readOnly,"Recovery directory is read-only");
    ensure(required>=0 && (available<0 || (available>=reserve && available-reserve>=required)),
           "Not enough free space to create a recovery copy");
}

QString token() { return QUuid::createUuid().toString(QUuid::Id128); }

QString sessionOf(const QString &key)
{
    ensure(key.size()==65 && key.at(32)=='-' && valid(key.left(32)) && valid(key.right(32)),
           "Invalid recovery key");
    return key.left(32);
}

QString protectedPath(const QString &file)
{
    ensure(!file.isEmpty() && !file.contains(QChar::Null) && file.size()<=8192,"Invalid local path");
    const auto path=QDir::cleanPath(QDir::fromNativeSeparators(file));
    ensure(!path.startsWith("//") && QDir::isAbsolutePath(path),"Use an absolute local path");
#ifdef Q_OS_WIN
    ensure(path.size()>=3 && path.at(0).isLetter() && path.mid(1,2)==":/" && !path.mid(2).contains(':'),
           "Use a drive path without alternate streams");
#endif
    return path;
}

QString localPath(const QString &file)
{
    const auto path=protectedPath(file);
#ifdef Q_OS_WIN
    const auto drive=QDir::toNativeSeparators(path.left(3));
    const auto type=GetDriveTypeW(reinterpret_cast<LPCWSTR>(drive.utf16()));
    ensure(type==DRIVE_FIXED || type==DRIVE_REMOVABLE || type==DRIVE_RAMDISK,"Use a local drive");
#endif
    return path;
}

QString makeRoot(const QString &directory,Recovery::Kind kind)
{
    const auto base=localPath(directory);
    pkg::checkInputDirectory(base);
    const auto name=Recovery::folder(kind);
    const auto root=QDir(base).filePath(name);
    if (QDir(base).mkdir(name)) {
        pkg::checkInputDirectory(root);
        pkg::writeNewFile(root+"/format","WPE local state 1");
    } else {
        pkg::checkInputDirectory(root);
        QFile marker(root+"/format");
        pkg::openAssetInput(marker);
        ensure(marker.read(100)=="WPE local state 1","Unrecognized WPE state directory");
    }
    return root;
}

QString startSession(const QString &root,Lock &lock)
{
    pkg::checkInputDirectory(root);
    const auto session=token();
    ensure(QDir(root).mkdir(session),"Cannot create recovery session");
    const auto dir=QDir(root).filePath(session);
    pkg::writeNewFile(dir+"/session","WPE 1 "+session.toLatin1());
    lock=acquire(root,session);
    ensure(bool(lock),"Cannot start recovery session");
    return session;
}

Lock acquire(const QString &root,const QString &session)
{
    return lockAt(folder(root,session)+"/active.lock");
}

QString payload(const QString &root,const QString &session,const QString &id)
{
    ensure(valid(id),"Invalid recovery asset ID");
    return folder(root,session)+"/"+id+".assets";
}

bool reusable(const QString &root,const QString &session,const Assets &last,quint64 version)
{
    if (last.id.isEmpty() || last.version!=version) return false;
    const QFileInfo f(payload(root,session,last.id));
    if (!f.exists()) return false;
    checkExisting(f.absoluteFilePath());
    return f.size()==last.bytes && f.lastModified().toMSecsSinceEpoch()==last.modified;
}

Entry write(const QString &root,Entry entry,const std::function<void(QIODevice &)> &stream)
{
    auto &a=entry.assets;
    auto &doc=entry.image;
    auto &h=entry.header;
    const auto key=entry.key(),session=sessionOf(key);
    const auto name=record(root,key),data=payload(root,session,a.id);
    absent(name);
    const auto need=doc.scene.size()+doc.project.size()+doc.controls.size()+MaxLine+32;
    space(QFileInfo(name).absolutePath(),need+(stream ? a.bytes : 0));
    bool published=false;
    try {
        if (stream) {
            absent(data);
            atomic(data,[&](QIODevice &out) {
                Sink sink(out);
                stream(sink);
                ensure(sink.count==a.bytes,"Incomplete recovery assets");
                a.hash=sink.hash.result();
            });
            published=true;
            a.modified=QFileInfo(data).lastModified().toMSecsSinceEpoch();
        } else ensure(reusable(root,session,a,a.version),"Recovery assets changed");
        h.insert("format",Format);
        h.insert("asset",a.id);
        h.insert("assetBytes",a.bytes);
        h.insert("assetSha256",QString::fromLatin1(a.hash.toHex()));
        h.insert("sceneBytes",doc.scene.size());
        h.insert("projectBytes",doc.project.size());
        h.insert("baselineBytes",doc.controls.size());
        h.insert("protected",doc.inputDirectory);
        h.insert("newTitle",doc.newTitle);
        ensure(doc.scene.size()<=MaxPart && doc.project.size()<=MaxPart && doc.controls.size()<=MaxPart,
               "Recovery data exceeds document limits");
        const auto line=headerBytes(h);
        atomic(name,[&](QIODevice &out) {
            Sink sink(out);
            put(sink,line);
            put(sink,doc.scene);
            put(sink,doc.project);
            put(sink,doc.controls);
            put(out,sink.hash.result());
        });
    } catch (...) {
        if (published) QFile::remove(data);
        throw;
    }
    entry.image={};
    return entry;
}

Entry read(const QString &root,const QString &key) { return load(root,key,true); }

QJsonArray list(const QString &root,const QString &own,const Recovery::Resolve &resolve)
{
    pkg::checkInputDirectory(root);
    QList<QJsonObject> rows;
    for (const auto &session : QDir(root).entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden)) {
        if (!valid(session)) continue;
        try {
            const auto dir=folder(root,session);
            Lock lock;
            if (session!=own) lock=acquire(root,session);
            const bool busy=session!=own && !lock;
            for (const auto &id : checkpoints(dir)) {
                const auto key=session+"-"+id;
                QJsonObject row{{"key",key}};
                try {
                    const auto entry=load(root,key,false);
                    row=summary(entry,resolve);
                    const auto data=payload(root,session,entry.assets.id);
                    checkExisting(data);
                    ensure(QFileInfo(data).size()==entry.assets.bytes,"Missing or incomplete recovery assets");
                } catch (const pkg::Error &e) {
                    row.insert("error",QString::fromUtf8(e.what()));
                }
                row.insert("active",busy);
                row.insert("current",session==own);
                rows.append(row);
            }
        } catch (const pkg::Error &e) {
            rows.append(QJsonObject{{"error",QString::fromUtf8(e.what())},{"active",true}});
        }
    }
    std::stable_sort(rows.begin(),rows.end(),[](const auto &a,const auto &b) {
        return a.value("utcMs").toInteger()>b.value("utcMs").toInteger();
    });
    QJsonArray result;
    for (const auto &row : rows) result.append(row);
    return result;
}

void erase(const QString &root,const QString &key)
{
    const auto session=sessionOf(key),dir=folder(root,session);
    const auto target=read(root,key);
    const auto data=payload(root,session,target.assets.id);
    bool keep=false;
    for (const auto &id : checkpoints(dir)) {
        const auto other=session+"-"+id;
        if (other==key) continue;
        try {
            // A plausible but damaged header is not evidence that this
            // payload has no other users. Verify records before reclaiming it.
            if (read(root,other).assets.id==target.assets.id) keep=true;
        } catch (const pkg::Error &) { keep=true; } // An unreadable copy may still depend on it.
        if (keep) break;
    }
    ensure(QFile::remove(record(root,key)),"Cannot remove recovery record");
    if (!keep && QFileInfo::exists(data)) {
        checkExisting(data);
        ensure(QFile::remove(data),"Cannot remove unreferenced recovery assets");
    }
}

void tidy(const QString &root,const QString &session,Lock &lock)
{
    if (!lock || !lock->isLocked()) return;
    const auto dir=folder(root,session);
    const auto files=QDir(dir).entryList(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDir::Name);
    // Retire the session while exclusive. Never remove a directory containing
    // an unknown file, including a partial write left by an interrupted process.
    if (files==QStringList{"active.lock","session"} && QFile::remove(dir+"/session")) {
        lock.reset();
        QDir(root).rmdir(session);
    }
}

QString sourceStamp(const QString &file,const QString &metadata)
{
    const auto path=localPath(file);
    const QFileInfo f(path);
    if (!f.exists()) return {};
    QStringList files;
    if (f.isDir()) {
        pkg::checkInputDirectory(path);
        for (auto name : {"project.json","scene.pkg","scene.json","wpe-package.json"}) {
            const auto sibling=QDir(path).filePath(name);
            if (QFileInfo::exists(sibling)) files.append(sibling);
        }
    } else {
        files.append(path);
        const auto parent=f.absoluteDir();
        const auto sidecar=parent.filePath("project.json");
        if (f.suffix().compare("pkg",Qt::CaseInsensitive)==0 && QFileInfo::exists(sidecar))
            files.append(sidecar);
        if (f.fileName().compare("project.json",Qt::CaseInsensitive)==0)
            for (auto name : {"scene.pkg","scene.json","wpe-package.json"}) {
                const auto sibling=parent.filePath(name);
                if (QFileInfo::exists(sibling)) files.append(sibling);
            }
    }
    if (files.isEmpty()) return {};
    if (!metadata.isEmpty()) files.append(localPath(metadata));
    QByteArray marks;
    for (const auto &name : files) {
        pkg::checkInputFile(name);
        const QFileInfo info(name);
        marks+=info.fileName().toUtf8()+'\0'+QByteArray::number(info.size())+':'
                +QByteArray::number(info.lastModified().toMSecsSinceEpoch())+'\0';
    }
    return digest(marks);
}

QJsonArray recent(const QString &root,const Recovery::Resolve &resolve)
{
    QJsonArray result;
    for (const auto &value : readRecent(root)) {
        const auto path=inputOf(value);
        QJsonObject item{{"key",recentKey(value)},{"available",false}};
        try {
            const auto file=localPath(resolve(localPath(path)));
            item.insert("path",file);
            const QFileInfo info(file);
            if (info.isDir()) pkg::checkInputDirectory(file);
            else pkg::checkInputFile(file);
            if (value.isObject()) {
                const auto meta=localPath(resolve(localPath(value.toObject().value("project").toString())));
                item.insert("project",meta);
                pkg::checkInputFile(meta);
            }
            item.insert("available",true);
        } catch (const pkg::Error &) {}
        result.append(item);
    }
    return result;
}

void changeRecent(const QString &root,const QString &add,const QString &remove,const QString &metadata)
{
    auto lock=lockAt(root+"/recent.lock");
    ensure(bool(lock),"Recent project list is busy");
    const auto old=readRecent(root);
    QJsonArray next;
    if (!add.isEmpty()) {
        if (metadata.isEmpty()) next.append(localPath(add));
        else next.append(QJsonObject{{"path",localPath(add)},{"project",localPath(metadata)}});
    }
    const auto key=add.isEmpty() ? remove : recentKey(next.first());
    bool found=false;
    for (const auto &v : old) {
        if (recentKey(v)==key) { found=true; continue; }
        if (next.size()<20) next.append(v);
    }
    ensure(!add.isEmpty() || found,"Unknown recent project");
    if (old==next) return;
    const auto data=QJsonDocument(QJsonObject{{"format",Recent},{"paths",next}}).toJson(QJsonDocument::Compact);
    ensure(data.size()<=1024*1024,"Recent project list too large");
    atomic(root+"/recent.json",[&](QIODevice &out) { put(out,data); });
}

} // namespace wpe::scene::journal
