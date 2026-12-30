// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "native/watch.h"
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
