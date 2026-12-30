// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "native/watch.h"
#include "native/spectrum.h"
#include "native/shaderdiagnostics.h"
#include "scene/audio.h"
#include <QtEndian>
#include "scene/scripts.h"
#include "scene/watchpoints.h"
#include <QtTest>
#include <QPainter>
#include <QRegularExpression>

using namespace wpe;
class WatchTest final : public QObject {
    Q_OBJECT
private:
    const QString code=QString::fromUtf8(R"JS(// 🌠
export function update(v) {
    'use strict'
    const nested = () => { return 7; };
    const t = nested();
    if (v.x > t) return v; else return new Vec3(t, v.y, 0);
}
export function init(value) {
    return;
}
)JS");

    QJsonObject request{{"id",42},{"path","/origin"},{"trusted",true},
                        {"expressions",QJsonArray{"$return","v.y","t"}}};

    void populate(scene::Document &doc) const
    {
        doc.appendLayer({{"name","测试"},{"id",42},{"solid",true},{"image","models/util/solidlayer.json"},
            {"size","16 16"},{"origin",QJsonObject{{"value","24 50 0"},{"script",code},
                {"scriptproperties",QJsonObject{{"key",12}}},{"extra",true}}}}, {});
    }

private slots:
    void shaderErrors()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile log(dir.filePath("log.txt"));
        auto append=[&](const QByteArray &s) {
            QVERIFY(log.open(QIODevice::Append));
            QCOMPARE(log.write(s),s.size());
            log.close();
        };
        const QByteArray family="wpe_0123456789abcdef01234567";
        const auto message="Private\\shaders\\effects\\"+family+
                           "_test.frag(51,29-37): error X3014: do not forward source or log text";
        append(message+"\r\n");
        using Obj=QJsonObject;
        using Arr=QJsonArray;
        const Obj fx{{"file","effects/"+QString::fromLatin1(family)+"/effect.json"}};
        const Obj scene{{"objects",Arr{Obj{{"effects",Arr{fx}}}}}};
        ShaderDiagnostics diagnostics;
        diagnostics.arm(scene,log.fileName());
        append(QByteArray(message).replace(family,QByteArray("wpe_0123456789abcdef01234568"))+"\n");
        QVERIFY(diagnostics.error().isEmpty());
        append(message);
        QTest::qWait(180);
        QVERIFY(diagnostics.error().isEmpty());
        append("\n");
        QTest::qWait(180);
        const auto issue=diagnostics.error();
        QCOMPARE(issue,"Wallpaper Engine shader error X3014, pass test.frag, generated line 51");
        QCOMPARE(diagnostics.error(),issue);
        diagnostics.arm(Obj{},log.fileName());
        append(message+"\n");
        QVERIFY(diagnostics.error().isEmpty());
        diagnostics.arm(scene,log.fileName());
        QVERIFY(log.resize(0));
        QVERIFY(diagnostics.error().isEmpty());
        append(message+"\n");
        QTest::qWait(180);
        QVERIFY(diagnostics.error().isEmpty());
    }

    void audioBinding()
    {
        scene::Document doc("Binding",640,360,"#000000");
        doc.appendLayer({{"id",1},{"name","Test"},{"image","models/util/solidlayer.json"},{"solid",true},
                         {"brightness",QJsonObject{{"value",1},{"user","power"}}},
                         {"size","200 200"},{"origin","150 150 0"}},{});
        const auto layer=doc.get(1,"");
        const QJsonObject setup{{"bands",32},{"first",1},{"last",3},{"channel","average"},
                                {"gain",2.25},{"low",.2},{"high",1},{"aggregate","peak"}};
        auto stereo=setup;
        stereo.insert("channel","stereo");
        const auto combined=scene::audio::source(stereo);
        QVERIFY(combined.contains("data.left[i] + data.right[i]"));
        QCOMPARE(scene::audio::settings(combined),stereo);
        const auto source=scene::audio::source(setup);
        QCOMPARE(scene::audio::settings(source),setup);
        QVERIFY(scene::audio::settings(source+"\n").isEmpty());
        auto bad=setup;
        bad.insert("channel","left; other");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::audio::bind(doc,1,"/alpha",bad));
        bad=setup;
        bad.insert("last",0);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::audio::bind(doc,1,"/alpha",bad));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::audio::bind(doc,1,"/brightness",setup));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::audio::bind(doc,1,"/origin",setup));
        QCOMPARE(doc.get(1,""),layer);
        scene::audio::bind(doc,1,"/alpha",setup);
        QCOMPARE(doc.get(1,"/alpha/script"),source);
        const auto info=scene::audio::inspect(doc);
        QCOMPARE(info.value("targets").toArray().size(),2);
        QCOMPARE(info.value("consumers").toArray().size(),1);
        doc.undo();
        QCOMPARE(doc.get(1,""),layer);
        doc.redo();
        QTemporaryDir temp;
        doc.exportProject(temp.filePath("project"),"packed","Test");
        scene::Document reopened(temp.filePath("project/project.json"));
        QCOMPARE(scene::audio::inspect(reopened),info);
        const auto modified=source+"\n// custom";
        doc.editScript(1,"/alpha",modified);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::audio::bind(doc,1,"/alpha",setup));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::audio::bind(doc,1,"/alpha",QJsonValue::Null));
        QCOMPARE(doc.get(1,"/alpha/script"),modified);
        doc.undo();
        scene::audio::bind(doc,1,"/alpha",QJsonValue::Null);
        QCOMPARE(doc.get(1,"/alpha"),1);
        QCOMPARE(doc.get(1,"/brightness/user"),"power");
    }

    void audioProtocol()
    {
        QJsonObject input{{"listen",false}};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,SpectrumProbe{input});
        input={{"listen",true},{"bands",24}};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,SpectrumProbe{input});
        input={{"listen",true},{"samples",64},{"intervalMs",500}};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,SpectrumProbe{input});
        for (int bands : {16,32,64}) {
            SpectrumProbe probe({{"listen",true},{"bands",bands}});
            const auto script=probe.document.get(1,"/color/script").toString();
            QVERIFY(script.contains("engine.AUDIO_RESOLUTION_"+QString::number(bands)));
            QVERIFY(!script.contains('@'));
            QTemporaryDir scratch;
            const auto folder=scratch.filePath("project");
            probe.document.exportProject(folder,"packed","Audio");
            QFile metadata(folder+"/project.json");
            QVERIFY(metadata.open(QFile::ReadOnly));
            const auto general=QJsonDocument::fromJson(metadata.readAll()).object().value("general").toObject();
            QVERIFY(general.value("supportsaudioprocessing").toBool());
            QVERIFY(general.value("properties").isObject());
            scene::Document opened(folder+"/project.json");
            QCOMPARE(opened.get(1,"/color/script"),script);

            // Protocol fixture only. No test signal or substitute audio renderer.
            QByteArray bytes(24+bands*12,0);
            qToLittleEndian<quint32>(probe.signature,bytes.data());
            qToLittleEndian<quint32>(20,bytes.data()+4);
            qToLittleEndian<quint64>(0x3ff0000000000000ull,bytes.data()+8);
            qToLittleEndian<quint32>(bands,bytes.data()+16);
            const auto data=bytes.size()-12;
            qToLittleEndian<quint32>(0x40000000u,bytes.data()+data);
            qToLittleEndian<quint32>(0x3f800000u,bytes.data()+data+8);
            const int rows=(bytes.size()/3+15)/16;
            auto paint=[&]() {
                QImage frame(probe.size(),QImage::Format_RGB32);
                frame.fill(Qt::black);
                QPainter p(&frame);
                for (int i=0;i<bytes.size()/3;++i) {
                    const int x=int((i%16+.5)*frame.width()/16);
                    const int y=frame.height()-1-int((i/16+.5)*frame.height()/rows);
                    p.fillRect(x-3,y-3,7,7,QColor(quint8(bytes[i*3]),quint8(bytes[i*3+1]),quint8(bytes[i*3+2])));
                }
                p.end();
                return frame;
            };
            auto seal=[&](){
                quint32 hash=2166136261u;
                for (int i=0;i<bytes.size();++i) if (i<20 || i>=24) hash=(hash^quint8(bytes[i]))*16777619u;
                qToLittleEndian<quint32>(hash,bytes.data()+20);
            };
            seal();
            auto image=paint();
            const auto result=probe.decode(image);
            QCOMPARE(result.value("sequence"),20);
            QCOMPARE(result.value("seconds"),1);
            QCOMPARE(result.value("left").toArray().size(),bands);
            QCOMPARE(result.value("left").toArray().last(),2);
            QCOMPARE(result.value("right").toArray().last(),0);
            QCOMPARE(result.value("average").toArray().last(),1);
            QCOMPARE(result.value("stereo").toArray().last(),1);
            image.setPixelColor(20,image.height()-1-int(.5*image.height()/rows),Qt::black);
            QVERIFY(probe.decode(image).isEmpty());
            bytes[25]=1;
            QVERIFY(probe.decode(paint()).isEmpty());
            qToLittleEndian<quint32>(0x7fc00000u,bytes.data()+24);
            seal();
            QVERIFY(probe.decode(paint()).isEmpty());
        }
    }

    void points()
    {
        const auto found=scene::script::callbacks(code);
        QCOMPARE(found.size(),2);
        const auto &cb=found.first();
        QCOMPARE(cb.name,"update");
        QCOMPARE(cb.parameters,QStringList{"v"});
        QCOMPARE(cb.variables,QStringList({"nested","t"}));
        QCOMPARE(cb.statements.keys(),QList<int>({4,5,6}));
        QCOMPARE(cb.exits.size(),2);
        QVERIFY(code.left(cb.bodyStart).endsWith("'use strict'"));
        for (const auto &e : cb.exits) {
            QCOMPARE(e.line,6);
            QVERIFY(code.mid(e.start,e.end-e.start).startsWith("return"));
        }
        QCOMPARE(found.last().exits.size(),1);
        QCOMPARE(found.last().exits.at(0).expressionStart,-1);
        QCOMPARE(scene::script::callbacks("export async function update(v) { return v; }").size(),0);
        QVERIFY_EXCEPTION_THROWN(scene::script::callbacks("export function bad(){{"),pkg::Error);
    }
    void invalid()
    {
        scene::Document doc("Probe",640,360,"#000000");
        populate(doc);
        const auto original=doc.status();
        auto reject=[&](const QString &key,const QJsonValue &v) {
            auto r=request;
            r.insert(key,v);
            QVERIFY_EXCEPTION_THROWN(ScriptProbe(doc,r),pkg::Error);
        };
        for (const auto &name : {"func()","a=1","v[0]","v.x+1","a.constructor","a.__proto__.b",
                                "v.x\\u002e","return","v.x\n","v/*hello*/.x","a; throw 2", "value?.x"})
            reject("expressions",QJsonArray{name});
        reject("trusted",false);
        reject("expressions",QJsonArray{});
        reject("expressions",QJsonArray{"a","a"});
        reject("expressions",QJsonArray{"a","b","c","d","e"});
        reject("event","absent");
        reject("line",6);
        reject("expectedHash","old");
        reject("samples",61);
        reject("intervalMs",1001);
        reject("mode","entry");
        reject("path","/origin/script");
        auto r=request;
        r.insert("mode","before");
        r.insert("line",3);
        r.insert("expressions",QJsonArray{"v.x"});
        QVERIFY_EXCEPTION_THROWN(ScriptProbe(doc,r),pkg::Error);
        r.insert("line",5);
        ScriptProbe valid(doc,r);
        QCOMPARE(doc.status(),original);
    }
    void copyAndRejectCorruption()
    {
        scene::Document doc("Probe",640,360,"#000000");
        populate(doc);
        const auto status=doc.status();
        const auto raw=doc.get({},"");
        const auto rev=doc.revision();
        const auto assets=doc.assetVersion();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ScriptProbe plan(doc,request);
        plan.publish(doc,dir);
        scene::Document observed(dir.filePath("project/project.json"));
        const auto replacement=observed.get(42,"/origin/script").toString();
        QVERIFY(replacement!=code && replacement.contains("new DataView"));
        QVERIFY(scene::script::check(replacement).value("ok").toBool());
        QCOMPARE(observed.get(42,"/origin/scriptproperties"),doc.get(42,"/origin/scriptproperties"));
        QCOMPARE(observed.get(42,"/origin/extra"),true);
        const auto layers=observed.get({},"/objects").toArray();
        QCOMPARE(layers.size(),49);
        QImage image(720,400,QImage::Format_RGB32);
        image.fill(Qt::white);
        QVERIFY(plan.decode(image).isEmpty());
        // Read the pre-hit calibration pattern actually emitted into the copy.
        QRegularExpression waiting(R"rx(: new Vec3\((\d+)/255,(\d+)/255,(\d+)/255\))rx");
        QPainter p(&image);
        for (int i=0;i<48;i++) {
            const auto script=layers[i+1].toObject().value("color").toObject().value("script").toString();
            const auto m=waiting.match(script);
            QVERIFY(m.hasMatch());
            const QColor value(m.captured(1).toInt(),m.captured(2).toInt(),m.captured(3).toInt());
            p.fillRect((i%12)*60,(3-i/12)*100,60,100,value);
        }
        p.end();
        QCOMPARE(plan.decode(image).value("state"),"not-reached");
        ScriptProbe other(doc,request);
        QVERIFY(other.decode(image).isEmpty());
        image.setPixelColor(30,349,Qt::black);
        QVERIFY(plan.decode(image).isEmpty());
        image.fill(Qt::black);
        QVERIFY(plan.decode(image).isEmpty());
        QCOMPARE(doc.status(),status);
        QCOMPARE(doc.revision(),rev);
        QCOMPARE(doc.assetVersion(),assets);
        QCOMPARE(doc.get({},""),raw);
        doc.undo();
        QCOMPARE(doc.rowCount(),0);
        doc.redo();
        QCOMPARE(doc.get({},""),raw);
        QTemporaryDir stale;
        doc.editScript(42,"/origin","export function update(v) { return v; }");
        QVERIFY_EXCEPTION_THROWN(plan.publish(doc,stale),pkg::Error);
        QVERIFY(!QFile::exists(stale.filePath("project/scene.pkg")));
    }
};

QTEST_GUILESS_MAIN(WatchTest)
#include "tst_watch.moc"
