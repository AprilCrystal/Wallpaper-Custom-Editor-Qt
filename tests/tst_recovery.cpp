// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/recovery.h"
#include "scene/journal.h"
#include <QtTest>
#include <limits>

using namespace wpe;
using namespace wpe::scene;

namespace {
QByteArray read(const QString &name)
{
    QFile f(name);
    pkg::openAssetInput(f);
    return f.readAll();
}

QJsonObject layer()
{
    return {{"id",1},{"name","Sample"},{"text","Hello"},{"unknown",42},
            {"alpha",QJsonObject{{"script","custom code must remain intact"},{"value",0.5}}}};
}

void corrupt(const QString &name)
{
    QFile f(name);
    QVERIFY(f.open(QIODevice::ReadWrite));
    QVERIFY(f.seek(f.size()-1));
    const auto byte=f.read(1);
    QVERIFY(f.seek(f.size()-1));
    QCOMPARE(f.write(QByteArray(1,char(byte[0]^1))),1);
}
} // namespace

class RecoveryTest final : public QObject {
    Q_OBJECT
private slots:
    void streamAndBranch()
    {
        QTemporaryDir tmp;
        Document doc("Stream",640,360,"#141414");
        auto file=std::make_shared<QTemporaryFile>();
        const QByteArray media(1024*1024+3,'M');
        QVERIFY(file->open());
        QCOMPARE(file->write(media),media.size());
        doc.appendLayer(layer(),{{"misc/author.dat","raw"}},{{"materials/test.tex",{"TEX",file,media.size()}}});
        file.reset();
        Recovery r;
        r.configure(tmp.path(),0);
        r.attach(doc,"Test");
        auto saved=doc.status();
        const auto first=r.save();
        QCOMPARE(doc.status(),saved);
        QVERIFY(!first["reused"].toBool());
        const auto a=first["key"].toString();
        const auto stamp=doc.editStamp();
        doc.set(1,"/alpha",0.9);
        QCOMPARE(doc.editStamp(),stamp+1);
        const auto second=r.save();
        QVERIFY(second["reused"].toBool());
        const auto b=second["key"].toString();
        QCOMPARE(second["assetSha256"],first["assetSha256"]);
        doc.undo();
        doc.undo();
        QVERIFY(!doc.dirty());
        doc.appendLayer({{"id",2},{"text","branch"}},{{"other.dat","other"}});
        const auto third=r.save();
        QVERIFY(!third["reused"].toBool());
        QVERIFY(third["assetSha256"]!=first["assetSha256"]);
        QCOMPARE(r.list().size(),3);
        auto recovered=r.restore(a);
        QVERIFY(recovered->dirty());
        QVERIFY(!recovered->status()["canUndo"].toBool());
        QCOMPARE(recovered->get(1,""),layer());
        QCOMPARE(recovered->assets().readEntry("materials/test.tex",media.size()+3),"TEX"+media);
        QCOMPARE(recovered->assets().readEntry("misc/author.dat",100),"raw");
        r.remove(a);
        auto changed=r.restore(b);
        QCOMPARE(changed->get(1,"/alpha/value").toDouble(),0.9);
        QCOMPARE(changed->get(1,"/alpha/script"),layer()["alpha"].toObject()["script"]);
        r.remove(b);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,r.restore(b));
        r.remove(third["key"].toString());
        QCOMPARE(r.list().size(),0);
        // A restored document has its own private data even after removal.
        recovered->set(1,"/text","Test");
        recovered->undo();
        QCOMPARE(recovered->get(1,"/text"),"Hello");
        recovered->redo();
        recovered->save(tmp.filePath("fork.pkg"));
        Document fork(tmp.filePath("fork.pkg"));
        QCOMPARE(fork.get(1,"/text"),"Test");
        QCOMPARE(fork.assets().readEntry("materials/test.tex",media.size()+3),"TEX"+media);
    }

    void propertiesAndRecent()
    {
        QTemporaryDir tmp;
        const auto origin=tmp.filePath("source");
        QVERIFY(QDir(tmp.path()).mkdir("source"));
        const auto pkgFile=origin+"/scene.pkg", project=origin+"/project.json";
        pkg::writeNewFile(project,R"({"type":"scene","workshopid":"source","other":{"a":123},"general":{"properties":{"flag":{"type":"bool","value":true}}}})");
        Document initial("Project",800,600,"#141414");
        initial.appendLayer(layer(),{{"unused","untouched"}});
        initial.save(pkgFile);
        const auto bytes=read(pkgFile),meta=read(project);
        Recovery r;
        r.configure(tmp.path(),5);
        QString key;
        {
            Document doc(project);
            r.attach(doc,"Properties",project);
            QCOMPARE(r.recent().size(),1);
            r.remember(pkgFile);
            r.remember(project);
            QCOMPARE(r.recent().size(),2);
            const auto first=r.recent().first().toObject()["key"].toString();
            QCOMPARE(r.recentPath(first),project);
            r.forget(first);
            QCOMPARE(r.recent().size(),1);
            QVERIFY_THROWS_EXCEPTION(pkg::Error,r.recentPath(first));
            doc.setControlValues({{"flag",false}});
            QVERIFY(r.status()["pending"].toBool());
            key=r.save()["key"].toString();
            QVERIFY(!r.status()["pending"].toBool());
            doc.undo();
            doc.redo();
            QVERIFY(r.status()["pending"].toBool());
            QCOMPARE(read(project),meta);
            QCOMPARE(read(pkgFile),bytes);
            QCOMPARE(r.list().first().toObject()["sourceState"],"sameInfo");
        }
        r.finish();
        QVERIFY(QFile::rename(project,origin+"/source.json"));
        QCOMPARE(r.list().first().toObject()["sourceState"],"unavailable");
        auto copy=r.restore(key);
        QVERIFY(copy->dirty() && copy->requiresProject());
        QCOMPARE(copy->controls()["flag"].toObject()["value"].toBool(),false);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,copy->save(tmp.filePath("unsafe.pkg")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,copy->exportProject(origin+"/inside","packed","Private",{}));
        copy->exportProject(tmp.filePath("recovered"),"packed","Private",{});
        Document again(tmp.filePath("recovered"));
        QCOMPARE(again.controls(),copy->controls());
        QCOMPARE(read(tmp.filePath("recovered/scene.pkg")),bytes);
        const auto old=journal::read(journal::makeRoot(tmp.path()),key);
        QCOMPARE(QJsonDocument::fromJson(old.image.project).object()["other"].toObject()["a"],123);
        QVERIFY(!QJsonDocument::fromJson(read(tmp.filePath("recovered/project.json"))).object().contains("workshopid"));
        QCOMPARE(read(origin+"/source.json"),meta);
        QCOMPARE(read(pkgFile),bytes);
    }

    void lockedAndCorrupt()
    {
        QTemporaryDir tmp;
        Recovery editor,other;
        editor.configure(tmp.path(),0);
        other.configure(tmp.path(),0);
        Document doc("Some",640,360,"#000102");
        editor.attach(doc,"Sample");
        doc.appendLayer(layer(),{{"misc/a","A"}});
        const auto one=editor.save()["key"].toString();
        doc.appendAsset("misc/b","B");
        const auto two=editor.save()["key"].toString();
        QCOMPARE(other.list().size(),2);
        QVERIFY(other.list().first().toObject()["active"].toBool());
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.restore(one));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.remove(one));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.restore("../"+two));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.configure(tmp.path(),4));
        const auto root=journal::makeRoot(tmp.path());
        const auto session=journal::sessionOf(two);
        const auto entry=journal::read(root,two);
        const auto asset=journal::payload(root,session,entry.assets.id);
        const auto dir=root+"/"+session;
        // An abandoned upload under a foreign name must be ignored.
        pkg::writeNewFile(dir+"/untouched.tmp","handle with care");
        editor.finish();
        QVERIFY(other.verify(one)["verified"].toBool());
        corrupt(asset);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.restore(two));
        QCOMPARE(other.restore(one)->get(1,""),layer());
        const auto record=dir+"/"+two.right(32)+".wpe";
        corrupt(record);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.restore(two));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.remove(two));
        other.remove(one);
        QCOMPARE(read(dir+"/untouched.tmp"),"handle with care");
        QVERIFY(QFileInfo::exists(asset));
    }

    void storageFailures()
    {
        constexpr qint64 MiB=1024*1024;
        QVERIFY_THROWS_EXCEPTION(pkg::Error,journal::checkCapacity(true,4*MiB,MiB));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,journal::checkCapacity(false,2*MiB-1,MiB));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,journal::checkCapacity(false,4*MiB,std::numeric_limits<qint64>::max()));
        journal::checkCapacity(false,2*MiB,MiB);
        QTemporaryDir tmp;
        Document doc("Storage",640,360,"#000000");
        doc.appendLayer({{"id",1},{"name","Broken reference"},{"image","models/missing.json"}},{});
        Recovery r;
        r.configure(tmp.path(),0);
        r.attach(doc,"Private");
        const auto key=r.save()["key"].toString();
        auto before=r.verify(key);
        QVERIFY(before["verified"].toBool());
        QCOMPARE(before["missingAssets"].toArray().size(),1);
        QCOMPARE(before["missingAssets"].toArray().first().toObject()["resolution"],"library-unchecked");
        auto checked=r.verify(key,tmp.path());
        QCOMPARE(checked["missingAssets"].toArray().first().toObject()["resolution"],"unresolved");
        QCOMPARE(checked["missingAssets"].toArray().first().toObject()["path"],"models/missing.json");

        const auto root=journal::makeRoot(tmp.path()),session=journal::sessionOf(key);
        auto entry=journal::read(root,key);
        entry.header["key"]=session+"-"+journal::token();
        entry.assets={journal::token(),{},1,2*MiB,0};
        const QDir dir(root+"/"+session);
        const auto files=dir.entryList(QDir::Files|QDir::Hidden|QDir::System);
        auto partial=[](QIODevice &sink){sink.write(QByteArray(MiB,'x'));};
        auto fail=[&](QIODevice &sink){partial(sink); throw pkg::Error("simulated interrupted I/O");};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,journal::write(root,entry,fail));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,journal::write(root,entry,partial));
        entry.assets.bytes=MiB;
        entry.header["title"]=QString(65536,'x'); // fail after the new payload was committed
        QVERIFY_THROWS_EXCEPTION(pkg::Error,journal::write(root,entry,partial));
        QCOMPARE(dir.entryList(QDir::Files|QDir::Hidden|QDir::System),files);
        QCOMPARE(r.verify(key),before);

        const auto one=tmp.filePath("before.pkg"),two=tmp.filePath("after.pkg");
        doc.save(one);
        r.remember(one);
        const auto first=r.recent();
#ifdef Q_OS_WIN
        // Only the temporary index owned by this test is made read-only.
        const auto index=root+"/recent.json";
        const auto perms=QFile::permissions(index);
        QVERIFY(QFile::setPermissions(index,QFileDevice::ReadOwner));
        const auto restore=qScopeGuard([&]{QFile::setPermissions(index,perms);});
        doc.set(1,"/name","Second");
        doc.save(two);
        r.noteSaved(two);
        QVERIFY(!r.status()["recentError"].toString().isEmpty());
        QCOMPARE(r.recent(),first);
        QCOMPARE(Document(two).get(1,"/name"),"Second");
        QCOMPARE(r.restore(key)->get(1,"/name"),"Broken reference");
#endif
    }

    void sharedPayload()
    {
        QTemporaryDir tmp;
        Recovery r;
        r.configure(tmp.path(),0);
        Document doc("Shared",640,360,"#000000");
        doc.appendLayer(layer(),{});
        r.attach(doc,"Shared");
        const auto first=r.save()["key"].toString();
        doc.set(1,"/text","Another");
        const auto second=r.save()["key"].toString();
        r.finish();
        const auto root=journal::makeRoot(tmp.path()),session=journal::sessionOf(second);
        const auto entry=journal::read(root,second);
        const auto data=journal::payload(root,session,entry.assets.id);
        const auto record=root+"/"+session+"/"+second.right(32)+".wpe";
        auto original=read(record);
        QFile changed(record);
        QVERIFY(changed.open(QIODevice::ReadWrite));
        const auto pos=original.indexOf(entry.assets.id.toLatin1());
        QVERIFY(pos>=0 && changed.seek(pos));
        QCOMPARE(changed.write(journal::token().toLatin1()),32);
        changed.close();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,r.restore(second));
        r.remove(first);
        QVERIFY(QFileInfo::exists(data));
        QVERIFY(changed.open(QIODevice::WriteOnly|QIODevice::Truncate));
        QCOMPARE(changed.write(original),original.size());
        changed.close();
        QCOMPARE(r.restore(second)->get(1,"/text"),"Another");
        r.remove(second);
        QVERIFY(!QDir(root+"/"+session).exists());
    }

    void asynchronous()
    {
        QTemporaryDir tmp;
        Document doc("Async",640,360,"#000102");
        Recovery r;
        r.configure(tmp.path(),5);
        r.attach(doc,"Sample");
        doc.appendLayer(layer(),{{"misc/blob",QByteArray(2*1024*1024,'A')}});
        r.poll();
        QVERIFY(!r.status()["saving"].toBool());
        QTest::qWait(5050);
        r.poll();
        QVERIFY(r.status()["saving"].toBool());
        doc.set(1,"/text","editing again");
        QTRY_VERIFY_WITH_TIMEOUT((r.poll(), !r.status()["saving"].toBool()),10000);
        QCOMPARE(r.status()["error"].toString(),QString());
        const auto key=r.status()["lastKey"].toString();
        QVERIFY(r.status()["pending"].toBool());
        QCOMPARE(r.restore(key)->get(1,"/text"),"Hello");
        QCOMPARE(doc.get(1,"/text"),"editing again");
        const auto manual=r.save()["key"].toString();
        QCOMPARE(r.list().size(),2);
        doc.save(tmp.filePath("saved.pkg"));
        r.poll();
        QCOMPARE(r.list().size(),1);
        QCOMPARE(r.restore(manual)->get(1,"/text"),"editing again");
        r.finish(true);
        QCOMPARE(r.list().size(),1);
    }
};

QTEST_GUILESS_MAIN(RecoveryTest)
#include "tst_recovery.moc"
