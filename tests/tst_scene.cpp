// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/document.h"
#include "scene/properties.h"
#include "scene/scripts.h"

#include <QAbstractItemModelTester>
#include <QJsonDocument>
#include <QtTest>

using namespace wpe;
using scene::Document;

#include "scene_sample.h"

static QByteArray readBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw pkg::Error(file.errorString());
    return file.readAll();
}

class SceneTest : public QObject {
    Q_OBJECT
private slots:
    void syntax()
    {
        using namespace scene::script;
        const QString source=QString::fromUtf8(
            "// 天空 🌤\r\nconst a = /[{}]/;\nexport function update(value) { return value + engine.runtime; }\n");
        const auto early=check("const w=engine.canvasSize.x; export function update(v){ return w; }");
        QVERIFY(early.value("ok").toBool());
        const auto notes=early.value("diagnostics").toArray();
        QCOMPARE(notes.size(),1);
        QCOMPARE(notes.first().toObject().value("code"),"early-canvas");
        const auto late=check("const w=()=>engine.canvasSize.x; export function update(v){ return w(); }");
        QVERIFY(late.value("diagnostics").toArray().isEmpty());
        const auto report=check(source,true);
        QVERIFY(report.value("ok").toBool());
        QCOMPARE(report.value("events").toArray().first().toString(),QString("update"));
        const auto symbols=report.value("symbols").toArray();
        QCOMPARE(symbols.size(),2);
        QCOMPARE(symbols[1].toObject().value("start").toInt(),source.indexOf("update"));
        QCOMPARE(symbols[1].toObject().value("line").toInt(),3);
        QCOMPARE(symbols[1].toObject().value("column").toInt(),17);
        bool native=false;
        for (const auto &v : report.value("tokens").toArray()) {
            const auto row=v.toObject();
            if (row.value("kind")=="native") {
                QCOMPARE(source.mid(row.value("start").toInt(),row.value("length").toInt()),QString("engine"));
                native=true;
            }
        }
        QVERIFY(native);
        QCOMPARE(check("export function init(v) { return v; }").value("errors").toInt(),0);
        QCOMPARE(check("while(true) {}").value("errors").toInt(),0); // parsed, never evaluated
        for (const auto &bad : QStringList{"export function broken( {", "export const a = ;", "export function update(v){",
                                           "export function init(){} export function init(){}"}) {
            const auto d=check(bad);
            QVERIFY(!d.value("ok").toBool());
            QVERIFY(d.value("errors").toInt()>0);
            QVERIFY(d.value("diagnostics").toArray().first().toObject().value("column").toInt()>0);
        }
        const auto matches=find("雾🌤 X\nxx x","x",Qt::CaseInsensitive,true,"雲");
        QCOMPARE(matches.value("count").toInt(),2);
        QCOMPARE(matches.value("matches").toArray().last().toObject().value("column").toInt(),4);
        QCOMPARE(matches.value("source").toString(),QString("雾🌤 雲\nxx 雲"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,check(QString(MaxUnits+1,' ')));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,check(QString(QChar::Null)));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,find("source","",Qt::CaseInsensitive,false));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,find(QString(1024,'x'),"x",Qt::CaseInsensitive,false,QString(512,'a')));
    }

    void scriptAuthoring()
    {
        using namespace scene::script;
        Document doc("Tests",640,360,"#345678");
        const auto object=QJsonDocument::fromJson(R"json({
            "id":1, "origin":{"value":"32 32 0","user":"existing","script":"export function init(v){return v;}",
            "scriptproperties":{"gain/0":{"value":0.8,"user":"rate","keep":1},"tag":"abc"},
            "animation":{"preserve":1},"extra":{"keep":true}},
            "image":"models/util/solidlayer.json","size":"32 32",
            "effects":[{"file":"effects/example/effect.json","passes":[{"constantshadervalues":{"bar/size ":3}}]}]
        })json").object();
        doc.appendLayer(object,{});
        const auto snapshot=doc.get(1,"");
        const auto info=describe(object,"/origin");
        QVERIFY(info.value("attached").toBool() && info.value("bound").toBool() && info.value("animation").toBool());
        QCOMPARE(info.value("type").toString(),QString("Vec3"));
        const auto sha=info.value("sha256").toString();
        const auto source=QString("export function update(v) { return v; }\r\n");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/image",source));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/origin/value",source));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/origin",source,{},"outdated"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/origin",source,{{"gain/0",true}}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/origin","export function ("));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/origin",""));
        QCOMPARE(doc.get(1,""),snapshot);
        doc.editScript(1,"/origin",source,{{"gain/0",.45},{"tag","test"}},sha);
        QCOMPARE(doc.get(1,"/origin/scriptproperties/gain~10/value").toDouble(),.45);
        QCOMPARE(doc.get(1,"/origin/scriptproperties/gain~10/keep").toInt(),1);
        QCOMPARE(doc.get(1,"/origin/scriptproperties/gain~10/user").toString(),QString("rate"));
        QCOMPARE(doc.get(1,"/origin/scriptproperties/tag").toString(),QString("test"));
        QCOMPARE(doc.get(1,"/origin/script").toString(),source);
        doc.undo();
        QCOMPARE(doc.get(1,""),snapshot);
        doc.redo();
        doc.editScript(1,"/origin",QJsonValue::Null);
        QVERIFY(!doc.get(1,"/origin").toObject().contains("script"));
        QCOMPARE(doc.get(1,"/origin/user").toString(),QString("existing"));
        QVERIFY(doc.get(1,"/origin/extra/keep").toBool() && doc.get(1,"/origin/animation/preserve").toInt()==1);
        doc.editScript(1,"/visible",source);
        doc.editScript(1,"/effects/0/passes/0/constantshadervalues/bar~1size ",source);
        QCOMPARE(list(doc.get({},"").toObject()).value("count").toInt(),2);
        QTemporaryDir dir;
        const auto path=dir.filePath("test.pkg");
        doc.save(path);
        Document opened(path);
        QCOMPARE(opened.get({},""),doc.get({},""));
        for (int i=0;i<4;++i) doc.undo();
        QCOMPARE(doc.get(1,""),snapshot);
        doc.arrange({1},"lock");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editScript(1,"/origin",source));
    }

    void scriptDeclarations()
    {
        using namespace scene::script;
        QTemporaryDir dir;
        const auto folder=dir.filePath("ui/dist/monaco/autocomplete");
        QVERIFY(QDir().mkpath(folder));
        pkg::writeNewFile(folder+"/lib.sceneScript.d.ts",
            "interface A {\n base: Number;\n}\ninterface B extends A {\n tag: String;\n}\ndeclare let engine: B;\n");
        Symbols api(dir.path());
        QVERIFY(api.installed());
        QCOMPARE(api.complete("engine.").value("items").toArray().size(),2);
        QCOMPARE(api.complete("engine.ba").value("items").toArray().first().toObject().value("name").toString(),QString("base"));
        QCOMPARE(api.complete("scriptProperties.x",{{"x1",42}}).value("items").toArray().size(),1);
        QCOMPARE(Symbols().complete("engine.").value("items").toArray().size(),0);
        QCOMPARE(templates().size(),2);
    }

    void controlsAndConditions()
    {
        const auto initial=QJsonDocument::fromJson(R"JSON([
            {"op":"add","key":"group1","definition":{"text":"Sky","type":"group"}},
            {"op":"add","key":"flag","definition":{"text":"Toggle","type":"bool","value":true}},
            {"op":"add","key":"tone","definition":{"text":"Hue","type":"color","value":"0.5 0.25 1","condition":"flag.value"}},
            {"op":"add","key":"mode","definition":{"text":"Mode","type":"combo","options":[
                {"label":"A","value":"1"},{"label":"B","value":"2"}],"value":"1"}},
            {"op":"add","key":"speed","definition":{"text":"Rate","type":"slider","min":-1,"max":1,"value":0.25,
                "condition":"(flag.value && mode.value == 1) || !flag.value"}}
        ])JSON").array();
        Document doc("Properties",640,360,"#000000");
        const auto root=doc.get({},"").toObject();
        const auto preview=scene::authorControls({},initial,root);
        QVERIFY(!doc.dirty());
        doc.editControls(initial);
        QCOMPARE(doc.controls(),preview);
        QVERIFY(doc.requiresProject());
        QCOMPARE(doc.status().value("undoCount").toInt(),1);
        const auto index=scene::controlIndex(preview);
        QCOMPARE(index.value("shown").toInt(),5);
        QCOMPARE(index.value("warnings").toInt(),0);
        QCOMPARE(index.value("properties").toArray().last().toObject().value("group").toString(),QString("group1"));
        auto rule=[&](const QString &s){return scene::displayCondition(preview,s);};
        QCOMPARE(rule("mode.value == 1 && speed.value >= .25").value("state").toString(),QString("shown"));
        QCOMPARE(rule("mode.value === 1").value("state").toString(),QString("hidden"));
        QCOMPARE(rule("mode.value === '1'").value("state").toString(),QString("shown"));
        QCOMPARE(rule("!flag.value || speed.value < -1e-2").value("state").toString(),QString("hidden"));
        QCOMPARE(rule("unknown.value").value("state").toString(),QString("unbound"));
        for (const QString &bad : QStringList{"flag.value()","a.constructor()","speed.value=0",
                                            QString(30,'!')+"true","'x",QString(2049,'a')}) {
            QVERIFY(rule(bad).contains("error"));
            QVERIFY(rule(bad).value("visible").toBool());
        }
        doc.setControlValues({{"flag",false}});
        QCOMPARE(scene::controlIndex(doc.controls()).value("shown").toInt(),4);
        doc.undo();
        auto apply=[&](QByteArray data){doc.editControls(QJsonDocument::fromJson(data).array());};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(R"([{"op":"move","key":"mode","to":1},{"op":"remove","key":"flag"}])"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(R"([{"op":"edit","key":"flag","definition":{"value":0}}])"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(R"([{"op":"edit","key":"speed","definition":{"step":0}}])"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(R"([{"op":"edit","key":"speed","definition":{"condition":"absent.value"}}])"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(R"([{"op":"add","key":"flag","definition":{"type":"bool","value":false,"text":"bad"}}])"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(R"([{"op":"add","key":"x","definition":{"type":"combo","value":"0","text":"bad","options":[{"label":"a","value":"0"},{"label":"b","value":"0"}]}}])"));
        QCOMPARE(doc.controls(),preview);
        doc.redo();
        doc.undo();
        apply(R"([{"op":"move","key":"speed","to":1},{"op":"edit","key":"tone","definition":{"text":"Tint"}}])");
        QCOMPARE(scene::controlOrder(doc.controls()).at(1),QString("speed"));
        QCOMPARE(doc.controls().value("tone").toObject().value("text").toString(),QString("Tint"));
        doc.undo();
        QCOMPARE(doc.controls(),preview);
        doc.undo();
        QVERIFY(!doc.requiresProject() && !doc.dirty());
    }

    void typedBindings()
    {
        Document doc("Bindings",640,360,"#000000");
        const auto layer=QJsonDocument::fromJson(R"({
            "id":1,"name":"Plate","image":"models/util/solidlayer.json","size":"64 64","origin":"32 32 0",
            "alpha":{"value":0.75,"extra":7,"script":"preserved","scriptproperties":{"a/b":{"value":0.6,"keep":1}}},
            "effects":[{"file":"effects/test/effect.json","passes":[{"constantshadervalues":{"gain ":1.0}}]}]
        })").object();
        doc.appendLayer(layer,{});
        doc.editControls(QJsonDocument::fromJson(R"([
            {"op":"add","key":"switch1","definition":{"type":"bool","text":"Visible","value":false}},
            {"op":"add","key":"amount","definition":{"type":"slider","text":"Amount","min":0,"max":1,"value":0.3}},
            {"op":"add","key":"choice","definition":{"type":"combo","text":"Choice","value":"a","options":[{"label":"A","value":"a"}]}}
        ])").array());
        const auto before=doc.get(1,"");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.bindProperty(1,"/visible","amount"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.bindProperty(1,"/alpha/script","amount"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.bindProperty(1,"/alpha/scriptproperties/a/b","amount"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.bindProperty(1,"/visible",QJsonObject({{"name","choice"},{"condition","b"}})));
        QCOMPARE(doc.get(1,""),before);
        doc.bindProperty(1,"/visible",QJsonObject{{"name","choice"},{"condition","a"}});
        QVERIFY(doc.get(1,"/visible/value").toBool());
        const auto removeChoice=QJsonDocument::fromJson(R"([
            {"op":"edit","key":"choice","definition":{"value":"b","options":[{"label":"B","value":"b"}]}}
        ])").array();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editControls(removeChoice));
        QCOMPARE(doc.controls().value("choice").toObject().value("value").toString(),QString("a"));
        doc.bindProperty(1,"/effects/0/visible","switch1");
        doc.bindProperty(1,"/effects/0/passes/0/constantshadervalues/gain ","amount");
        doc.bindProperty(1,"/alpha/scriptproperties/a~1b","amount");
        doc.bindProperty(1,"/alpha","amount");
        QCOMPARE(doc.get(1,"/alpha/value").toDouble(),.75);
        QCOMPARE(doc.get(1,"/alpha/scriptproperties/a~1b/user").toString(),QString("amount"));
        QCOMPARE(doc.get(1,"/alpha/scriptproperties/a~1b/keep").toInt(),1);
        QCOMPARE(doc.get(1,"/alpha/extra").toInt(),7);
        QCOMPARE(doc.get(1,"/alpha/script").toString(),QString("preserved"));
        doc.bindProperty(1,"/alpha",QJsonValue::Null);
        QVERIFY(!doc.get(1,"/alpha").toObject().contains("user"));
        QJsonArray erase{QJsonObject{{"op","remove"},{"key","amount"}}};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.editControls(erase));
        for (int i=0;i<6;++i) doc.undo();
        QCOMPARE(doc.get(1,""),before);
        doc.editControls(erase);
        QVERIFY(!doc.controls().contains("amount"));
        doc.undo();
        QVERIFY(doc.controls().contains("amount"));
    }

    void arrangeLayers()
    {
        Sample sample;
        Document doc(sample.pkg);
        QAbstractItemModelTester check(&doc,QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto initial=doc.get({},"");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.arrange({9,4},"group"));
        QVERIFY(!doc.dirty());
        const auto group=doc.arrange({9,12},"group","Pair").first();
        QCOMPARE(doc.get(group,"/parent").toInteger(),4);
        QCOMPARE(doc.get(9,"/parent").toInteger(),group);
        QCOMPARE(doc.get(12,"/parent").toInteger(),group);
        auto copy=doc.arrange({group,9},"duplicate");
        QCOMPARE(copy.size(),1);
        auto root=copy.first();
        QVERIFY(root!=group);
        QCOMPARE(doc.get(root,"/parent").toInteger(),4);
        QCOMPARE(doc.status().value("objects").toInt(),7);
        doc.arrange(copy,"back");
        QCOMPARE(doc.get({},"/objects/0/id").toInteger(),root);
        auto child=doc.get({},"/objects/1/id").toInteger();
        QCOMPARE(doc.get(child,"/parent").toInteger(),root);
        QCOMPARE(doc.get(child,"/visible"),doc.get(9,"/visible"));
        doc.arrange(copy,"lock");
        auto status=doc.status();
        QVERIFY(doc.locked(child));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.arrange(copy,"delete"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.set(child,"/origin","1 1 1"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,doc.setLayerGroup({{9,{{"origin","4 5 6"}}},{child,{{"origin","0 0 0"}}}}));
        QCOMPARE(doc.get(9,"/origin").toString(),QString("-1 2 3"));
        QCOMPARE(doc.status(),status);
        const auto file=sample.tmp.filePath("group.pkg");
        doc.save(file);
        Document reopened(file);
        QCOMPARE(reopened.get({},""),doc.get({},""));
        QVERIFY(reopened.locked(child));
        doc.arrange(copy,"unlock");
        doc.arrange(copy,"delete");
        QCOMPARE(doc.status().value("objects").toInt(),4);
        for (int i=0;i<6;++i) doc.undo();
        QCOMPARE(doc.get({},""),initial);
        doc.redo();
        QCOMPARE(doc.get(9,"/parent").toInteger(),group);
    }

    void blankDocument()
    {
        for (const auto &color : {"black", "00aaff", "#123", "#12345678", "#FFEE00\n", "#00XX00"})
            QVERIFY_THROWS_EXCEPTION(pkg::Error, Document("new", 1920, 1080, color));
        for (int n : {-1, 0, 15, 8193}) {
            QVERIFY_THROWS_EXCEPTION(pkg::Error, Document("new", n, 1080, "#000000"));
            QVERIFY_THROWS_EXCEPTION(pkg::Error, Document("new", 1920, n, "#000000"));
        }
        for (const auto &title : {"", "   ", "bad\tname", "\ntitle"})
            QVERIFY_THROWS_EXCEPTION(pkg::Error, Document(title, 16, 16, "#00aaff"));
        QTemporaryDir dir;
        Document doc("  新画布  ", 16, 8192, "#FF0000");
        QCOMPARE(doc.get({}, "/general/orthogonalprojection/width").toInt(), 16);
        QCOMPARE(doc.get({}, "/general/orthogonalprojection/height").toInt(), 8192);
        QCOMPARE(doc.get({}, "/general/clearcolor").toString().section(' ', 0, 0).toDouble(), 1.);
        QCOMPARE(doc.rowCount(), 0);
        QVERIFY(!doc.dirty());
        QCOMPARE(doc.revision(), quint64(0));
        QCOMPARE(doc.assetVersion(), quint64(0));
        QCOMPARE(doc.assets().version(), "PKGV0024");
        QCOMPARE(doc.assets().entries().size(), 1);
        const auto folder = dir.filePath("export");
        const auto result = doc.exportProject(folder, "packed", {});
        QCOMPARE(result.value("title").toString(), "新画布");
        const auto meta = QJsonDocument::fromJson(readBytes(folder + "/project.json")).object();
        QCOMPARE(meta.value("title").toString(), "新画布");
        QCOMPARE(meta.value("general").toObject().value("properties"), QJsonValue(QJsonObject{}));
        QCOMPARE(Document(folder).get({}, ""), doc.get({}, ""));
        QCOMPARE(doc.exportProject(dir.filePath("second"), "loose", "override").value("title").toString(), "override");
    }

    void appendHistoryAndResources()
    {
        QTemporaryDir dir;
        Document doc("导入", 1280, 720, "#abcdEF");
        QAbstractItemModelTester tester(&doc, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy resets(&doc, &Document::modelReset);
        auto *archive = &doc.assets();
        const QJsonObject layer{{"id", 2}, {"name", "image"}, {"image", "models/cloud.json"}};
        const QString tex = "materials/cloud.tex";
        const QByteArray pixels("a\0bc", 4);
        const QMap<QString, QByteArray> files{
            {"models/cloud.json", R"({"material":"materials/cloud.json"})"},
            {"materials/cloud.json", R"({"passes":[{"textures":["cloud"]}]})"}, {tex, pixels}};
        doc.appendLayer(layer, files);
        QVERIFY(doc.dirty());
        QCOMPARE(doc.rowCount(), 1);
        QCOMPARE(doc.assets().entries().size(), 4);
        QCOMPARE(doc.revision(), quint64(1));
        const auto imageVersion = doc.assetVersion();
        QVERIFY(imageVersion != 0);
        QCOMPARE(archive->readRange(tex, 1, 2), QByteArray("\0b", 2));
        QCOMPARE(archive->readRange(tex, 4, 0), QByteArray());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive->readRange(tex, 3, 2));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive->readEntry(tex, 3));
        archive->extract(tex, dir.filePath("copy.tex"));
        QCOMPARE(readBytes(dir.filePath("copy.tex")), pixels);
        QCOMPARE(doc.resources(2).value("counts").toObject().value("local").toInt(), 3);
        const QPersistentModelIndex old(doc.index(0, 0));
        doc.set(2, "/name", "changed");
        QCOMPARE(doc.revision(), quint64(1));
        QVERIFY(old.isValid());
        const QString fx = "effects/first.json";
        doc.appendEffect(2, {{"file", fx}}, {{fx, "{}"}});
        QVERIFY(!old.isValid());
        const auto effectVersion = doc.assetVersion();
        QVERIFY(effectVersion != imageVersion);
        doc.appendEffect(2, {{"file", "effects/builtin.json"}}, {});
        QCOMPARE(doc.assetVersion(), effectVersion);
        QCOMPARE(doc.get(2, "/effects").toArray().size(), 2);
        QCOMPARE(doc.revision(), quint64(3));
        QCOMPARE(doc.status().value("undoCount").toInt(), 4);
        const auto saved = dir.filePath("new.pkg");
        doc.save(saved);
        QVERIFY(!doc.dirty());
        for (const auto &format : {QString("packed"), QString("loose")}) {
            const auto folder = dir.filePath(format);
            QCOMPARE(doc.exportProject(folder, format, {}).value("files").toInt(), 5);
            Document reopened(folder);
            QCOMPARE(reopened.get({}, ""), doc.get({}, ""));
            QCOMPARE(reopened.assets().readEntry(fx, 2), "{}");
            QCOMPARE(reopened.assets().readEntry(tex, 4), pixels);
            const auto repacked = dir.filePath(format + ".pkg");
            reopened.save(repacked);
            QCOMPARE(readBytes(repacked), readBytes(saved));
        }
        doc.undo();
        QCOMPARE(doc.get(2, "/effects").toArray().size(), 1);
        QCOMPARE(doc.assetVersion(), effectVersion);
        doc.undo();
        QVERIFY(!doc.get(2, "").toObject().contains("effects"));
        QCOMPARE(doc.assetVersion(), imageVersion);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive->readEntry(fx, 2));
        doc.undo();
        QCOMPARE(doc.get(2, "").toObject(), layer);
        doc.undo();
        QCOMPARE(doc.rowCount(), 0);
        QCOMPARE(doc.assetVersion(), quint64(0));
        QCOMPARE(doc.revision(), quint64(6));
        QCOMPARE(archive->entries().size(), 1);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive->readRange(tex, 0, 1));
        for (int i = 0; i < 4; ++i) doc.redo();
        QCOMPARE(doc.assetVersion(), effectVersion);
        QCOMPARE(doc.revision(), quint64(9));
        QVERIFY(!doc.dirty());
        for (int i = 0; i < 4; ++i) doc.undo();
        auto replacement = files;
        replacement[tex] = "new!";
        doc.appendLayer(layer, replacement);
        QVERIFY(doc.assetVersion() != imageVersion);
        QCOMPARE(archive, &doc.assets());
        QCOMPARE(archive->readEntry(tex, 4), "new!");
        QCOMPARE(archive->entries().size(), 4);
        QCOMPARE(resets.size(), 13);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.redo());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive->readEntry(fx, 2));
    }

    void appendPreservesSource()
    {
        const QByteArray raw = QByteArray("\xef\xbb\xbf") +
            "{\r\n \"objects\" : [ {\"id\":1, \"effects\":[{\"unknown\":4.40000} \t]},"
            "{\"id\":2,\"effects\":[  ]}, {\"id\":3, \"script\":\"keep }[]\" }\r\n ], \"extra\":1e+10 }";
        Sample sample(raw);
        Document doc(sample.pkg);
        const auto original = readBytes(sample.pkg);
        doc.appendLayer({{"id", 7}, {"parent", 1}}, {{"assets/new", "data"}});
        QCOMPARE(doc.rowCount(doc.index(0, 0)), 1);
        QCOMPARE(doc.index(0, 0, doc.index(0, 0)).data(Document::IdRole).toInt(), 7);
        for (int id : {1, 2, 3}) doc.appendEffect(id, {{"file", "a.json"}}, {});
        auto expected = raw;
        expected.replace("4.40000}", "4.40000},{\"file\":\"a.json\"}");
        expected.replace("[  ]", "[{\"file\":\"a.json\"}  ]");
        expected.replace("\"keep }[]\" }", "\"keep }[]\",\"effects\":[{\"file\":\"a.json\"}] },{\"id\":7,\"parent\":1}");
        const auto edited = sample.tmp.filePath("added.pkg");
        doc.save(edited);
        QCOMPARE(pkg::Archive(edited).readEntry("scene.json", 4096), expected);
        QCOMPARE(pkg::Archive(edited).readEntry("keep.bin", 2), QByteArray("\0X", 2));
        QCOMPARE(pkg::Archive(edited).readEntry("assets/new", 4), "data");
        for (int i = 0; i < 4; ++i) doc.undo();
        const auto restored = sample.tmp.filePath("restored.pkg");
        doc.save(restored);
        QCOMPARE(readBytes(restored), original);
        QCOMPARE(readBytes(sample.pkg), original);
    }

    void invalidAppendKeepsHistory()
    {
        Sample sample(R"({"objects":[{"id":4,"effects":false}]})");
        Document doc(sample.pkg);
        doc.appendLayer({{"id", 6}}, {{"models/a.json", "{}"}});
        doc.appendEffect(6, {{"file", "fx.json"}}, {{"fx.json", "{}"}});
        doc.undo();
        const auto state = doc.status();
        const auto before = doc.get({}, "");
        const auto revision = doc.revision(), version = doc.assetVersion();
        QSignalSpy resets(&doc, &Document::modelReset);
        for (const auto &layer : QList<QJsonObject>{{}, {{"id", 6}}, {{"id", 7}, {"parent", 7}},
                                                    {{"id", -1}}, {{"id", 1.5}}, {{"id", 7}, {"parent", 99}}})
            QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.appendLayer(layer, {}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.appendEffect(4, {{"file", "fx.json"}}, {}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.appendEffect(100, {{"file", "fx.json"}}, {}));
        for (auto path : {"scene.json", "SCENE.JSON", "keep.bin", "../bad", "n:ads", "aux", "models",
                          "MODELS/b.json", "models/a.json/child", "project.JSON", "preview.png", "wpe-package.json"})
            QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.appendLayer({{"id", 7}}, {{path, "x"}}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.appendLayer({{"id", 7}}, {{"foo", "x"}, {"foo/bar", "y"}}));
        QMap<QString, QByteArray> tooLarge;
        const QByteArray sharedMiB(1024 * 1024, 'x');
        for (int i = 0; i < 4096; ++i) tooLarge.insert(QString::number(i), sharedMiB);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.appendLayer({{"id", 7}}, tooLarge));
        QCOMPARE(doc.status(), state);
        QCOMPARE(doc.get({}, ""), before);
        QCOMPARE(doc.assets().entries().size(), 3);
        QCOMPARE(doc.revision(), revision);
        QCOMPARE(doc.assetVersion(), version);
        QCOMPARE(resets.size(), 0);
        doc.redo();
        QCOMPARE(doc.assets().readEntry("fx.json", 2), "{}");
    }

    void nonSceneDescriptor()
    {
        for (const auto &type : {QString("Video"), QString("WEB")}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            const auto path = dir.filePath("project.json");
            put(path, QJsonDocument(QJsonObject{{"type", type}, {"file", "../ignored"}}).toJson());
            for (const auto &entry : {path, dir.path()}) {
                try {
                    Document doc(entry);
                    QFAIL("Non-scene descriptor opened");
                } catch (const pkg::Error &e) {
                    QVERIFY(QString::fromUtf8(e.what()).startsWith("Unsupported " + type.toLower() + " project"));
                }
            }
        }
    }

    void references()
    {
        Sample sample(R"({"objects":[{"id":1,"image":"model.json"},{"id":2,"image":"models/util/solidlayer.json"}]})");
        put(sample.tmp.filePath("files/model.json"), R"({"material":"pass.json","puppet":"missing.mdl"})");
        put(sample.tmp.filePath("files/pass.json"),
            R"({"passes":[{"shader":"genericimage2","textures":["a"]}],"dependencies":["model.json"]})");
        QVERIFY(QDir(sample.tmp.path()).mkpath("files/materials"));
        put(sample.tmp.filePath("files/materials/a.tex"), "binary");
        put(sample.tmp.filePath("wpe-package.json"),
            R"({"format":"wpe-pkg-1","version":"PKGV0021","entries":["scene.json","model.json","pass.json","materials/a.tex"]})");
        Document doc(sample.tmp.path());
        const auto graph = doc.resources(1);
        QVERIFY(graph["issues"].toArray().isEmpty());
        QCOMPARE(graph["edges"].toArray().size(), 7);
        QCOMPARE(graph["counts"].toObject()["local"].toInt(), 4);
        QCOMPARE(graph["counts"].toObject()["external"].toInt(), 2);
        QCOMPARE(graph["counts"].toObject()["unresolved"].toInt(), 1);
        QCOMPARE(doc.resources()["edges"].toArray().size(), 8);
        doc.set(1, "/image", "../outside.json");
        QCOMPARE(doc.resources(1)["edges"].toArray().size(), 1);
        doc.undo();
        QCOMPARE(doc.resources(1), graph);
    }

    void tree()
    {
        Sample sample;
        Document doc(sample.pkg);
        QAbstractItemModelTester tester(&doc, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QCOMPARE(doc.rowCount(), 1);
        auto root = doc.index(0, 0);
        QCOMPARE(root.data().toString(), "root");
        QCOMPARE(doc.rowCount(root), 2);
        const auto first = doc.index(0, 0, root);
        QCOMPARE(first.parent(), root);
        QCOMPARE(first.data(Document::IdRole).toLongLong(), 9);
        QCOMPARE(first.data(Document::OrderRole).toInt(), 0);
        QCOMPARE(doc.tree().value("roots").toArray(), QJsonArray{4});
        QCOMPARE(doc.get(9, "/unknown/a~1b~0").toInt(), 5);
        QCOMPARE(doc.get({}, "/objects/1/id").toInt(), 4);
        QSignalSpy changed(&doc, &Document::dataChanged);
        doc.set(9, "/name", "new");
        QCOMPARE(first.data().toString(), "new");
        QCOMPARE(changed.size(), 1);
    }

    void bindingsAndHistory()
    {
        Sample sample;
        Document doc(sample.pkg);
        const auto initial = doc.get(9, "/visible").toObject();
        QCOMPARE(doc.bindings(9).size(), 2);
        QCOMPARE(doc.bindings(9).at(0).toObject()["resolution"].toString(), "missing");
        QCOMPARE(doc.bindings(9).at(1).toObject()["resolution"].toString(), "resolved");
        doc.set(9, "/visible", false);
        auto expected = initial;
        expected["value"] = false;
        QCOMPARE(doc.get(9, "/visible").toObject(), expected);
        doc.set(9, "/visible", false);
        QCOMPARE(doc.status()["undoCount"].toInt(), 1);
        doc.bind(9, "/visible", QJsonValue::Null);
        expected.remove("user");
        QCOMPARE(doc.get(9, "/visible").toObject(), expected);
        doc.undo();
        doc.undo();
        QVERIFY(!doc.dirty());
        const auto restored = sample.tmp.filePath("restored.pkg");
        doc.save(restored);
        QCOMPARE(pkg::Archive(restored).readEntry("scene.json", 10000), Scene);
        doc.redo();
        doc.redo();
        QCOMPARE(doc.get(9, "/visible").toObject(), expected);
        doc.bind(9, "/visible", "flag");
        doc.set(9, "/effects/0/visible", false);
        QCOMPARE(doc.get(9, "/effects/0/visible/user").toString(), "absent");
        doc.set(4, "/text", "a longer \"string\"\n☀");
        doc.set({}, "/general/zoom", 2.5);
        doc.set(9, "/origin", "10 20 0");
        const auto path = sample.tmp.filePath("after.pkg");
        doc.save(path);
        QVERIFY(!doc.dirty());
        Document reopened(path);
        QCOMPARE(reopened.get({}, ""), doc.get({}, ""));
        QCOMPARE(pkg::Archive(path).readEntry("keep.bin", 5), QByteArray("\0X", 2));
        doc.undo();
        QVERIFY(doc.dirty());
        doc.redo();
        QVERIFY(!doc.dirty());
        doc.undo();
        doc.set(9, "/origin", "4 5 6");
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.redo());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.save(path));
        QVERIFY(doc.dirty());
    }

    void scalarBindingAndWorkspace()
    {
        Sample sample;
        Document doc(sample.tmp.path());
        const QJsonObject binding{{"name", "flag"}, {"condition", "p"}};
        doc.bind(12, "/alpha", binding);
        QCOMPARE(doc.get(12, "/alpha/user").toObject(), binding);
        doc.bind(12, "/alpha", QJsonValue::Null);
        QCOMPARE(doc.get(12, "/alpha").toDouble(), 0.8);
        doc.undo();
        doc.undo();
        QVERIFY(!doc.dirty());
    }

    void independentProject_data()
    {
        QTest::addColumn<QString>("format");
        QTest::newRow("packed") << QString("packed");
        QTest::newRow("loose") << QString("loose");
    }

    void independentProject()
    {
        QFETCH(QString, format);
        const bool packed = format == "packed";
        Sample sample;
        const QJsonObject general{{"properties", QJsonObject{{"flag", QJsonObject{{"type", "bool"}}}}},
                                  {"extra", QJsonArray{1, "keep", true}}};
        QJsonObject expected{{"general", general}, {"version", 9}, {"contentrating", "Everyone"},
                             {"ratingsex", 1}, {"ratingviolence", 2}, {"tags", QJsonArray{"Cloud"}}};
        auto source = expected;
        for (auto key : {"type", "file", "title", "preview", "description", "workshopid", "author", "unknown"})
            source.insert(key, "../do-not-use");
        put(sample.project, QJsonDocument(source).toJson());
        Document doc(sample.pkg);
        doc.set(4, "/name", "renamed");
        doc.set(9, "/visible", false);
        doc.undo();
        const auto status = doc.status();
        QVERIFY(doc.dirty() && status.value("canRedo").toBool());
        const auto output = sample.tmp.filePath("独立项目");
        const auto png = QByteArray::fromBase64(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jRZkAAAAASUVORK5CYII=");
        const auto result = doc.exportProject(output, format, "  云层  ", png);
        const QJsonObject response{{"format", format}, {"title", "云层"}, {"files", 2}, {"preview", true},
                                   {"project", "project.json"}, {"entry", packed ? "scene.pkg" : "scene.json"}};
        QCOMPARE(result, response);
        QCOMPARE(doc.status(), status);
        QCOMPARE(readBytes(output + "/preview.png"), png);
        expected.insert("type", "scene");
        expected.insert("file", "scene.json");
        expected.insert("title", "云层");
        expected.insert("preview", "preview.png");
        const auto descriptor = output + "/project.json";
        QCOMPARE(QJsonDocument::fromJson(readBytes(descriptor)).object(), expected);
        const auto bytes = QByteArray(Scene).replace("\"root\"", "\"renamed\"");
        QCOMPARE(QFileInfo::exists(output + "/scene.pkg"), packed);
        QCOMPARE(QFileInfo::exists(output + "/wpe-package.json"), !packed);
        QCOMPARE(QFileInfo::exists(output + "/scene.json"), !packed);
        QVERIFY(!QFileInfo::exists(output + "/files"));
        if (!packed) {
            QCOMPARE(readBytes(output + "/scene.json"), bytes);
            QCOMPARE(readBytes(output + "/keep.bin"), QByteArray("\0X", 2));
        }
        for (const auto &input : {output, descriptor}) {
            Document reopened(input);
            QVERIFY(!reopened.dirty());
            QCOMPARE(reopened.get({}, ""), doc.get({}, ""));
            QCOMPARE(reopened.controls(), doc.controls());
            QCOMPARE(reopened.assets().version(), "PKGV0021");
            QCOMPARE(reopened.assets().entries().at(1).path, "keep.bin");
            QCOMPARE(reopened.assets().readEntry("scene.json", 10000), bytes);
            QCOMPARE(reopened.assets().readEntry("keep.bin", 2), QByteArray("\0X", 2));
            QVERIFY_THROWS_EXCEPTION(pkg::Error, reopened.exportProject(output + "/nested", format, {}));
            QVERIFY(!QFileInfo::exists(output + "/nested"));
        }
        Document copy(descriptor);
        const auto second = sample.tmp.filePath("second");
        const auto again = copy.exportProject(second, packed ? "loose" : "packed", {});
        QCOMPARE(again.value("title").toString(), "second");
        QVERIFY(!again.value("preview").toBool());
        QVERIFY(!QFileInfo::exists(second + "/preview.png"));
        expected.remove("preview");
        expected.insert("title", "second");
        QCOMPARE(QJsonDocument::fromJson(readBytes(second + "/project.json")).object(), expected);
        QCOMPARE(Document(second).get({}, ""), doc.get({}, ""));
        QVERIFY(!copy.dirty());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.exportProject(output, format, "duplicate"));
        QCOMPARE(doc.status(), status);
        doc.redo();
        QCOMPARE(doc.get(9, "/visible/value").toBool(), false);
        QCOMPARE(pkg::Archive(sample.pkg).readEntry("scene.json", 10000), Scene);
        QCOMPARE(QJsonDocument::fromJson(readBytes(sample.project)).object(), source);
    }

    void projectValidation()
    {
        Sample sample(Scene, false);
        Document doc(sample.pkg);
        const auto output = sample.tmp.filePath("new");
        const auto before = doc.status();
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.exportProject(output, "invalid", "valid"));
        for (const auto &title : {QString("  "), QString("  \nname"), QString("a\tb"), QString::fromLatin1("a\0b", 3)})
            QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.exportProject(output, "packed", title));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.exportProject(sample.tmp.filePath("missing/new"), "loose", {}));
        Document workspace(sample.tmp.path());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, workspace.exportProject(output, "packed", {}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, workspace.exportProject(sample.tmp.filePath("files/nested"), "loose", {}));
        QVERIFY(!QFileInfo::exists(output));
        doc.exportProject(output, "loose", {});
        const QJsonObject expected{{"file", "scene.json"}, {"type", "scene"}, {"title", "new"},
                                   {"general", QJsonObject{{"properties", QJsonObject{}}}}};
        QCOMPARE(QJsonDocument::fromJson(readBytes(output + "/project.json")).object(), expected);
        QCOMPARE(doc.status(), before);
    }

    void atomicLayerProperties()
    {
        const QByteArray raw = QByteArray("\xef\xbb\xbf") + "{\n  \"objects\":[\n    {\"id\":3, \"unknown\":1.5000000000000000,\n     \"text\":{\"script\":\"keep \\\"}[]\", \"value\" : \"x\", \"scriptproperties\":{\"id\":50}},\n     \"visible\":{\"user\":{\"name\":\"flag\",\"condition\":\"v\"}, \"value\":true},\n     \"origin\":{\"value\":\"1 2 3\",\"animation\":{\"f\":2}}\n    },{\"id\":4,\"text\":\"untouched\"}]\n}";
        Sample sample(raw);
        Document doc(sample.pkg);
        const auto before = doc.get(3, "");
        QSignalSpy changes(&doc, &Document::dataChanged);
        const QJsonObject fields{{"text", "第一行\n\"second\""}, {"origin", "-10 0.25 3"},
                                 {"scale", "-1 2 1"}, {"angles", "0 0 1.57"},
                                 {"alpha", 0.35}, {"visible", false}};
        doc.setLayerProperties(3, fields);
        QVERIFY(doc.dirty());
        QCOMPARE(changes.size(), 1);
        QCOMPARE(doc.status()["undoCount"].toInt(), 1);
        auto after = doc.get(3, "");
        QCOMPARE(doc.get(3, "/text/value"), fields["text"]);
        QCOMPARE(doc.get(3, "/origin/value"), fields["origin"]);
        QCOMPARE(doc.get(3, "/visible/value"), fields["visible"]);
        QCOMPARE(doc.get(3, "/origin/animation/f").toInt(), 2);
        QCOMPARE(doc.get(3, "/visible/user/condition").toString(), "v");
        QCOMPARE(doc.get(3, "/text/scriptproperties/id").toInt(), 50);
        for (const auto &key : {"scale", "angles", "alpha"})
            QCOMPARE(doc.get(3, "/" + QString(key)), fields.value(key));
        doc.setLayerProperties(3, fields);
        QCOMPARE(changes.size(), 1);
        doc.undo();
        QVERIFY(!doc.dirty());
        QCOMPARE(doc.get(3, ""), before);
        const auto restored = sample.tmp.filePath("undo.pkg");
        doc.save(restored);
        QCOMPARE(pkg::Archive(restored).readEntry("scene.json", 10000), raw);
        doc.redo();
        QCOMPARE(doc.get(3, ""), after);
        QCOMPARE(changes.size(), 3);
        const auto saved = sample.tmp.filePath("edited.pkg");
        doc.save(saved);
        const auto bytes = pkg::Archive(saved).readEntry("scene.json", 10000);
        QVERIFY(bytes.contains("\"unknown\":1.5000000000000000"));
        QVERIFY(bytes.contains("\"script\":\"keep \\\"}[]\", \"value\" : "));
        QVERIFY(bytes.contains("{\"id\":4,\"text\":\"untouched\"}"));
        Document reopened(saved);
        QCOMPARE(reopened.get(3, ""), after);
        doc.undo();
        QVERIFY(doc.dirty());
        doc.redo();
        QVERIFY(!doc.dirty());
    }

    void invalidLayerEditPreservesRedo()
    {
        Sample sample;
        Document doc(sample.pkg);
        doc.setLayerProperties(9, {{"alpha", 0.2}});
        doc.undo();
        const auto before = doc.get({}, "");
        const auto status = doc.status();
        QSignalSpy changes(&doc, &Document::dataChanged);
        const QList<QJsonObject> invalid{
            {}, {{"id", 1}}, {{"origin", "0 0"}}, {{"scale", "nan 1 2"}},
            {{"angles", true}}, {{"alpha", -1}}, {{"alpha", 1.001}},
            {{"origin", "9 8 7"}, {"alpha", 0.3}, {"text", "not a text layer"}},
            {{"origin", "3 4 5"}, {"visible", "false"}}, {{"visible", QJsonObject{{"value", false}}}},
            {{"script", "reject"}}, {{"parent", 3}}
        };
        for (const auto &fields : invalid) {
            QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.setLayerProperties(9, fields));
            QCOMPARE(doc.get({}, ""), before);
            QCOMPARE(doc.status(), status);
        }
        QCOMPARE(changes.size(), 0);
        doc.redo();
        QCOMPARE(doc.get(9, "/alpha").toDouble(), 0.2);
    }

    void rejectedEdits()
    {
        Sample sample(Scene, false);
        Document doc(sample.pkg);
        QCOMPARE(doc.status()["hasProject"].toBool(), false);
        QCOMPARE(doc.bindings(9)[0].toObject()["resolution"].toString(), "noProject");
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.undo());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/id", 7));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/parent", 9));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set({}, "/objects/0/name", "n"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/origin", "nan 1 2"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/origin", "1 2"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/missing", true));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/visible", "true"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/visible/script", "x"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.bind(9, "/visible", "no"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.get(99, "/origin"));
        QVERIFY(!doc.dirty());
        QCOMPARE(doc.status()["undoCount"].toInt(), 0);
    }

    void invalidHierarchy_data()
    {
        QTest::addColumn<QByteArray>("raw");
        QTest::newRow("missing") << QByteArray("{}");
        QTest::newRow("duplicate") << QByteArray(R"({"objects":[{"id":1},{"id":1}]})");
        QTest::newRow("fraction") << QByteArray(R"({"objects":[{"id":1.2}]})");
        QTest::newRow("orphan") << QByteArray(R"({"objects":[{"id":1,"parent":3}]})");
        QTest::newRow("cycle") << QByteArray(R"({"objects":[{"id":7,"parent":5},{"id":5,"parent":7}]})");
    }

    void invalidHierarchy()
    {
        QFETCH(QByteArray, raw);
        Sample sample(raw);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, Document{sample.pkg});
    }
};

QTEST_GUILESS_MAIN(SceneTest)
#include "tst_scene.moc"
