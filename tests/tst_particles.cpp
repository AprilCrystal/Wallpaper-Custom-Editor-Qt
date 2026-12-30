// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/particles.h"
#include "scene/components.h"
#include "scene/assets.h"
#include <QtTest>

using namespace wpe;
using namespace wpe::scene::particles;
using Obj=QJsonObject;
using Arr=QJsonArray;

namespace {
const QString root="particles/test.json",leaf="particles/spark.json";
const QByteArray child=R"({
  "material":"materials/m.json","maxcount":25, "future" : [ 1.2300, "keep" ],
  "emitter":[{"name":"sphererandom","rate":7,"distancemin":2,"distancemax":5}],
  "initializer":[{"name":"lifetimerandom","min":1,"max":2,"extra":"stay"}],
  "operator":[{"name":"movement","gravity":"0 -4 0","id":1},{"name":"future","future":123}],
  "renderer":[{"name":"sprite"}],"controlpoint":[{"id":0,"flags":1},{"id":1,"flags":0}]
})";
const QByteArray parentBytes=R"({
 "material":"materials/m.json","maxcount":50,
 "emitter":[{"name":"boxrandom","rate":4}],
 "initializer":[{"name":"lifetimerandom","min":1,"max":2}],
 "children":[{"id":7,"name":"particles/spark.json","probability":0.75,"future":"keep"},
             {"id":8,"name":"particles/spark.json","probability":0.5}],
 "custom":{"v":9}
})";
Obj command(const QString &section,int index,Obj changes,const QString &node={})
{
    Obj cmd{{"op","set"},{"section",section},{"values",changes},{"node",node}};
    if (index>=0) cmd.insert("index",index);
    return cmd;
}
void fixture(scene::Document &doc)
{
    const Obj binding{{"value",1},{"user","globalSize"},{"script","keep()"},{"future",true}};
    doc.appendLayer({{"particle",root},{"id",1},{"instanceoverride",Obj{{"id",6},{"size",binding}}}},
                    {{root,parentBytes},{leaf,child},{"materials/m.json",R"({"passes":[{"shader":"test"}]})"}});
    doc.appendLayer({{"particle",root},{"id",2}},{});
}
Obj node(const Obj &state,int i) {return state.value("nodes").toArray().at(i).toObject();}
Obj systemAt(const Obj &state,int i=0) {return node(state,i).value("definition").toObject();}
Obj row(const Obj &def,const QString &section,int index=0) {return def.value(section).toArray().at(index).toObject();}
void write(const QString &root,const QString &path,const QByteArray &bytes)
{
    const auto file=QDir(root).filePath(path);
    QVERIFY(QDir().mkpath(QFileInfo(file).path()));
    pkg::writeNewFile(file,bytes);
}
} // namespace

class ParticleTest final : public QObject {
    Q_OBJECT
private slots:
    void singleReference()
    {
        scene::Document doc("Layers",640,360,"#000000");
        fixture(doc);
        const auto initial=inspect(doc,1),other=inspect(doc,2);
        const auto count=doc.assets().entries().size();
        const auto version=doc.assetVersion();
        QCOMPARE(initial["nodes"].toArray().size(),3);
        QCOMPARE(node(initial,1)["file"],node(initial,2)["file"]);
        QVERIFY(initial["particleCheck"].toObject()["ready"].toBool());
        const Arr steps{
            command("emitter",0,{{"rate",81}},"0"),
            command("initializer",0,{{"min",3},{"max",6}},"0"),
            command("children",0,{{"probability",.25}}),
            command("controlpoint",1,{{"pointer",true},{"offset","3 5 0"}},"0"),
            command("instance",-1,{{"size",2}})};
        const auto draft=preview(initial,steps);
        QVERIFY(draft["changed"].toBool());
        QCOMPARE(inspect(doc,1),initial);
        QCOMPARE(fields(draft,"0","emitter",0)["parameters"].toArray().at(0).toObject()["value"].toInt(),81);
        QCOMPARE(edit(doc,1,{},steps,initial["signature"].toString())["addedFiles"].toInt(),2);
        const auto changed=inspect(doc,1);
        QVERIFY_EXCEPTION_THROWN(edit(doc,1,{},steps,initial["signature"].toString()),pkg::Error);
        QVERIFY(changed["file"]!=initial["file"]);
        QCOMPARE(inspect(doc,2),other);
        QCOMPARE(node(changed,2)["file"],leaf);
        QCOMPARE(node(changed,2),node(initial,2));
        const auto file=node(changed,1)["file"].toString();
        QVERIFY(file!=leaf && file.startsWith("particles/wpe/"));
        const auto edited=doc.assets().readEntry(file,4096);
        QVERIFY(edited.contains(R"("future" : [ 1.2300, "keep" ])"));
        QCOMPARE(doc.assets().readEntry(root,4096),parentBytes);
        QCOMPARE(doc.assets().readEntry(leaf,4096),child);
        QCOMPARE(systemAt(changed,1),systemAt(draft,1));
        QCOMPARE(row(systemAt(changed),"children")["future"],"keep");
        QCOMPARE(row(systemAt(changed),"children")["probability"].toDouble(),.25);
        QCOMPARE(row(systemAt(changed,1),"initializer")["extra"],"stay");
        QCOMPARE(row(systemAt(changed,1),"controlpoint",1)["flags"].toInt(),1);
        const auto size=doc.get(1,"/instanceoverride/size").toObject();
        QCOMPARE(size["user"],"globalSize");
        QCOMPARE(size["script"],"keep()");
        QCOMPARE(size["value"].toInt(),2);
        QVERIFY(size["future"].toBool());
        QCOMPARE(doc.assets().entries().size(),count+2);
        QVERIFY(doc.assetVersion()!=version);
        doc.undo();
        QCOMPARE(doc.assets().entries().size(),count);
        QCOMPARE(doc.assetVersion(),version);
        QCOMPARE(inspect(doc,1),initial);
        doc.redo();
        QCOMPARE(inspect(doc,1),changed);
        QVERIFY(!edit(doc,1,{},steps)["changed"].toBool());
        doc.undo();
        QCOMPARE(inspect(doc,1),initial);
        doc.redo();
        QTemporaryDir tmp;
        for (const auto &format : QStringList{"packed","loose"}) {
            const auto target=tmp.filePath(format);
            doc.exportProject(target,format,"Check");
            scene::Document reopened(target+"/project.json");
            QCOMPARE(inspect(reopened,1),changed);
            QCOMPARE(inspect(reopened,2),other);
            QCOMPARE(reopened.assets().readEntry(leaf,4096),child);
            QCOMPARE(reopened.assets().readEntry(file,4096),edited);
        }
    }

    void invalidBatches()
    {
        scene::Document doc("Blanks",640,360,"#000000");
        fixture(doc);
        const auto before=inspect(doc,1);
        const auto state=doc.status();
        auto reject=[&](const Obj &cmd) {
            QVERIFY_EXCEPTION_THROWN(edit(doc,1,{},{command("system",-1,{{"maxcount",41}}),cmd}),pkg::Error);
            QCOMPARE(doc.status(),state);
            QCOMPARE(inspect(doc,1),before);
        };
        reject(command("emitter",0,{{"rate",-1}}));
        reject(command("system",-1,{{"maxcount",6.5}}));
        reject(command("system",-1,{{"maxcount",0}}));
        reject(command("system",-1,{{"material","outside"}}));
        reject(command("instance",-1,{{"colorn","1 2 3"}}));
        reject(command("instance",-1,{{"size",3}},"1"));
        reject(command("instance",-1,{{"controlpoint1","1 2 NaN"}}));
        reject(command("initializer",0,{{"min",5}},"0"));
        reject(command("initializer",0,{{"min",0}},"0"));
        reject(command("operator",1,{{"future",4}},"0"));
        reject(command("children",0,{{"name","new"}}));
        reject(command("emitter",0,{{"rate",5}},"0/1"));
        reject(command("emitter",0,{{"distancemax",1}},"0"));
        reject(command("controlpoint",8,{{"offset","1 2 3"}}));
        reject(command("controlpoint",0,{{"pointer",false}}));
        reject(command("controlpoint",1,{{"pointer","1"}}));
        reject({{"op","remove"},{"section","emitter"},{"index",0}});
        reject({{"op","remove"},{"section","initializer"},{"index",0}});
        reject({{"op","duplicate"},{"section","renderer"},{"node","1"},{"index",0}});
        reject({{"op","add"},{"section","operator"},{"name","movement"}});
        reject({{"op","move"},{"section","emitter"},{"index",0},{"to",-1}});
        reject({{"op","set"},{"section","system"},{"values",Obj{{"starttime",2}}},{"extra",5}});
        doc.arrange({1},"lock");
        QVERIFY(inspect(doc,1)["locked"].toBool());
        QVERIFY_EXCEPTION_THROWN(edit(doc,1,{},{command("instance",-1,{{"alpha",.4}})}),pkg::Error);
    }

    void libraryAndStructure()
    {
        QTemporaryDir lib;
        QVERIFY(lib.isValid());
        write(lib.path(),"particles/example.json",R"({"material":"materials/particle/halo.json",
            "emitter":[{"id":1,"name":"boxrandom","rate":1}],
            "initializer":[{"id":2,"name":"lifetimerandom","min":2,"max":3}]})");
        write(lib.path(),"materials/particle/halo.json",R"({"passes":[{"shader":"test"}]})");
        const auto entry=[](const QString &name){return "scenes/particleelementpreviews/"+name+"/particles/new_particle_system.json";};
        write(lib.path(),entry("sphererandom"),R"({"emitter":[{"id":1,"name":"sphererandom","rate":17}]})");
        write(lib.path(),entry("sprite"),R"({"renderer":[{"id":9,"name":"sprite"}]})");
        write(lib.path(),entry("movement"),R"({"operator":[{"name":"movement","script":"invalid"}]})");
        write(lib.path(),entry("angularmovement"),R"({"operator":[{"name":"movement"}]})");
        QCOMPARE(templates(lib.path()).size(),2);
        scene::Document doc("Systems",640,360,"#000000");
        const auto id=scene::addComponent(doc,lib.path(),"particle-basic")["id"].toInteger();
        QCOMPARE(doc.get(id,"/particle").toString(),"particles/example.json");
        const auto before=inspect(doc,id,lib.path());
        QVERIFY(before["particleCheck"].toObject()["ready"].toBool());
        const Arr steps{
            Obj{{"op","add"},{"section","emitter"},{"name","sphererandom"},{"values",Obj{{"rate",3}}}},
            Obj{{"op","move"},{"section","emitter"},{"index",1},{"to",0}},
            Obj{{"op","duplicate"},{"section","emitter"},{"index",0}},
            Obj{{"op","replace"},{"section","emitter"},{"index",2},{"name","sphererandom"}},
            Obj{{"op","remove"},{"section","emitter"},{"index",0}},
            Obj{{"op","add"},{"section","renderer"},{"name","sprite"}},
            command("controlpoint",3,{{"offset","12 -34 0"}}),
            command("instance",-1,{{"controlpoint3","45 12 0"}})};
        const auto draft=preview(before,steps);
        const auto def=systemAt(draft);
        QCOMPARE(def["emitter"].toArray().size(),2);
        QCOMPARE(row(def,"emitter",0)["rate"].toInt(),3);
        QCOMPARE(row(def,"emitter",1)["rate"].toInt(),17);
        QCOMPARE(row(def,"emitter",1)["id"].toInt(),1);
        QVERIFY(row(def,"emitter",0)["id"].toInt()>2);
        QCOMPARE(row(def,"controlpoint",3)["offset"],"12 -34 0");
        QCOMPARE(row(def,"renderer")["name"],"sprite");
        QCOMPARE(edit(doc,id,lib.path(),steps,before["signature"].toString())["addedFiles"].toInt(),1);
        QVERIFY(doc.get(id,"/instanceoverride/id").toInteger()>id);
        QCOMPARE(systemAt(inspect(doc,id,lib.path())),def);
        doc.undo();
        QCOMPARE(inspect(doc,id,lib.path()),before);
        doc.undo();
        QCOMPARE(doc.assets().entries().size(),1);
        doc.redo();
        doc.redo();
        QCOMPARE(systemAt(inspect(doc,id,lib.path())),def);
    }

    void brokenGraph()
    {
        scene::Document doc("References",640,360,"#000000");
        doc.appendLayer({{"id",1},{"particle",root}},{});
        auto broken=[&](const QByteArray &data) {
            doc.appendAsset(root,data);
            const auto revision=doc.revision();
            QVERIFY_EXCEPTION_THROWN(inspect(doc,1),pkg::Error);
            QCOMPARE(doc.revision(),revision);
            doc.undo();
        };
        broken(R"({"children":[{"name":"particles/test.json"}]})");
        broken(R"({"children":[{"name":"particles/../outside.json"}]})");
        broken(R"({"children":[{"name":"particles/missing.json"}]})");
        broken(R"({"emitter":[null]})");
        broken(R"({"controlpoint":false})");
        broken(R"({"renderer":1})");
    }

    void preserveBindingsAndFlags()
    {
        scene::Document doc("Flags",640,360,"#000000");
        doc.appendLayer({{"id",1},{"particle",root},{"instanceoverride",Obj{{"alpha",Obj{{"user","a"}}}}}},
                        {{root,R"({"material":"materials/m.json","controlpoint":[{"id":0,"flags":1},
                           {"id":1,"flags":17,"locktopointer":true},{"id":2,"flags":4}]})"}});
        QVERIFY(!inspect(doc,1)["particleCheck"].toObject()["ready"].toBool());
        QVERIFY_EXCEPTION_THROWN(edit(doc,1,{},{command("instance",-1,{{"alpha",.5}})}),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(edit(doc,1,{},{command("controlpoint",2,{{"pointer",true}})}),pkg::Error);
        edit(doc,1,{},{command("controlpoint",1,{{"pointer",false}})});
        const auto result=systemAt(inspect(doc,1));
        QCOMPARE(row(result,"controlpoint",0)["flags"].toInt(),1);
        QCOMPARE(row(result,"controlpoint",1)["flags"].toInt(),16);
        QCOMPARE(row(result,"controlpoint",1)["locktopointer"],false);
        QCOMPARE(row(result,"controlpoint",2)["flags"].toInt(),4);
    }
};

QTEST_GUILESS_MAIN(ParticleTest)
#include "tst_particles.moc"
