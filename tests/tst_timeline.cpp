// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/document.h"
#include "scene/timeline.h"
#include <QtTest>
#include "scene_sample.h"

using namespace wpe;
using namespace wpe::scene::timeline;
using Object=QJsonObject;
using Array=QJsonArray;

namespace {
Object edit(const QString &op,const QString &path="/origin",Object extra={},int id=4)
{
    extra.insert("op",op);
    extra.insert("id",id);
    extra.insert("path",path);
    return extra;
}
Object key(int frame,double value,int axis=0,const QString &type="linear")
{
    return edit("key","/origin",{{"frame",frame},{"channel",axis},{"value",value},{"interpolation",type}});
}
Object ref(int frame,int axis=0)
{
    return {{"frame",frame},{"channel",axis}};
}
Object shift(int offset,const Array &refs,const QString &op="move")
{
    return edit(op,"/origin",{{"keys",refs},{"offset",offset}});
}
Object prop(const Object &opt) { return edit("options","/origin",opt); }
const Slot origin{4,"/origin"};
const QByteArray raw=R"({
 "objects":[{"id":4,"image":"models/util/solidlayer.json","origin":{"value":"80 180 0",
 "script":"export function update(v){return v;}","scriptproperties":{"a":7},"user":"keep","future":123},
 "effects":[{"passes":[{"constantshadervalues":{"gain / ~":0.5}}]}]},
 {"id":11,"text":"title","origin":"0 3 0"}],
 "general":{"zoom":1.0},"camera":{},"version":5
})";
Object sampleData() { return QJsonDocument::fromJson(raw).object(); }
double x(const Draft &d,double f) { return sample(d.describe(origin),f).value("values").toArray().first().toDouble(); }
} // namespace

class TimelineTest final : public QObject {
    Q_OBJECT
private slots:
    void interpolationAndPlayback()
    {
        Draft d(sampleData());
        d.apply({edit("create"),key(60,560)});
        QCOMPARE(x(d,15),200.);
        QCOMPARE(x(d,60),560.);
        QCOMPARE(x(d,75),200.);
        d.apply({prop({{"mode","single"}})});
        QCOMPARE(x(d,75),560.);
        d.apply({prop({{"mode","mirror"}})});
        QCOMPARE(x(d,75),440.);
        d.apply({key(0,80,0,"smooth")});
        QVERIFY(qAbs(x(d,30)-213.480)<.1);
        d.apply({key(60,560,0,"smooth")});
        QVERIFY(qAbs(x(d,15)-130.820)<.1);
        QVERIFY(qAbs(x(d,52.5)-548.717)<.1);
        d.apply({key(0,80),key(60,560,0,"step")});
        QCOMPARE(x(d,59),80.);
        QCOMPARE(x(d,59.5),320.);
        QCOMPARE(x(d,60),560.);
        auto f=key(0,80,0,"custom");
        f.insert("front",Object{{"x",.55},{"y",240}});
        auto b=key(60,560,0,"custom");
        b.insert("back",Object{{"x",-.9},{"y",100}});
        d.apply({f,b});
        QVERIFY(qAbs(x(d,30)-486.417)<.1);
        QVERIFY(qAbs(x(d,52.5)-577.069)<.1);
        auto prev=x(d,9.5);
        d.apply({prop({{"relative",true}})});
        QVERIFY(qAbs(x(d,9.5)-prev)<1e-6);
        QCOMPARE(d.animation(origin)["c0"].toArray().at(0).toObject()["value"].toDouble(),0.);
        d.apply({prop({{"relative",false}}),key(0,80),key(60,560)});
        QCOMPARE(x(d,60),560.);
    }

    void continuousLoop()
    {
        Draft d(sampleData());
        d.apply({edit("create","/origin",{{"wraploop",true}}),key(30,560,0,"smooth"),
                 edit("key","/origin",{{"frame",0},{"channel",0},{"front",Object{{"x",1},{"y",120}}}})});
        QCOMPARE(d.animation(origin)["c0"].toArray().size(),2);
        QCOMPARE(effectiveKeys(d.animation(origin),0).size(),3);
        QVERIFY(qAbs(x(d,15)-365)<.1);
        QVERIFY(qAbs(x(d,45)-275)<.1);
        QCOMPARE(x(d,60),80.);
        QVERIFY_EXCEPTION_THROWN(d.apply({key(60,11)}),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(d.apply({prop({{"mode","single"}})}),pkg::Error);
        d.apply({prop({{"wraploop",false}}),key(60,310)});
        QVERIFY_EXCEPTION_THROWN(d.apply({prop({{"wraploop",true}})}),pkg::Error);
        QCOMPARE(x(d,60),310.);
    }

    void pasteKeySnapshots()
    {
        Draft d(sampleData());
        d.apply({edit("create"),key(4,100,0,"smooth")});
        auto snapshot=d.animation(origin)["c0"].toArray().last().toObject();
        snapshot.insert("future",Object{{"x",8}});
        auto paste=[](int frame,Object snapshot) {
            return edit("paste","/origin",{{"keys",Array{Object{{"channel",0},{"frame",frame},{"snapshot",snapshot}}}}});
        };
        d.apply({edit("delete","/origin",{{"keys",Array{ref(4)}}}),paste(33,snapshot)});
        QCOMPARE(x(d,33),100.);
        const auto before=d.animation(origin);
        snapshot.insert("frame",33);
        QCOMPARE(before["c0"].toArray().last().toObject(),snapshot);
        QVERIFY_EXCEPTION_THROWN(d.apply({paste(22,snapshot),paste(33,snapshot)}),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(d.apply({paste(61,snapshot)}),pkg::Error);
        snapshot.insert("front",Object{{"enabled",true},{"x",-2},{"y",0}});
        QVERIFY_EXCEPTION_THROWN(d.apply({paste(28,snapshot)}),pkg::Error);
        QCOMPARE(d.animation(origin),before);
    }

    void moveSetsAtomically()
    {
        Draft d(sampleData());
        d.apply({edit("create"),key(4,100),key(5,130),key(4,36,1)});
        d.apply({shift(1,{ref(4),ref(5),ref(4,1)})});
        QCOMPARE(x(d,5),100.);
        QCOMPARE(x(d,6),130.);
        d.apply({shift(2,{ref(5),ref(6)},"copy")});
        QCOMPARE(x(d,7),100.);
        QCOMPARE(x(d,8),130.);
        const auto before=d.animation(origin);
        for (const auto &step : Array{shift(1,{ref(5)}),shift(4,{ref(0),ref(0)}),shift(-12,{ref(5)}),
             shift(55,{ref(6)}),shift(1,{ref(23)}),key(61,70),key(4,8,3),
             prop({{"length",3}}),prop({{"length",2},{"scaleKeys",true}}),
             prop({{"fps",0}}),prop({{"mode","unknown"}}),edit("create"),edit("remove","/future"),
             edit("delete","/origin",{{"keys",Array{ref(0,2)}}}),edit("key","/origin",{{"frame",0},{"channel",1},
                   {"back",Object{{"x",.5},{"y",-7}}}})}) {
            QVERIFY_EXCEPTION_THROWN(d.apply({key(33,15),step}),pkg::Error);
            QCOMPARE(d.animation(origin),before);
        }
        d.apply({edit("delete","/origin",{{"keys",Array{ref(7),ref(8)}}}),
                 prop({{"length",120},{"scaleKeys",true}})});
        QCOMPARE(x(d,10),100.);
        QCOMPARE(x(d,12),130.);
        QCOMPARE(d.list()["keys"].toInt(),6);
    }

    void groupTiming()
    {
        Draft d(sampleData());
        d.apply({edit("create"),key(30,220),edit("create","/alpha"),edit("create","/scale"),
                 edit("link","/scale",{{"parent","/origin"}}),edit("link","/alpha",{{"parent","/origin"}})});
        QCOMPARE(option(d.animation(origin))["children"].toArray().size(),2);
        QVERIFY_EXCEPTION_THROWN(d.apply({edit("remove")}),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(d.apply({edit("link","/origin",{{"parent","/alpha"}})}),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(d.apply({edit("options","/alpha",{{"length",24}})}),pkg::Error);
        d.apply({edit("options","/alpha",{{"length",120},{"scaleKeys",true},{"fps",60},
                                         {"startpaused",true},{"name","pulse"}})});
        QCOMPARE(x(d,60),220.);
        for (const auto &row : d.list()["tracks"].toArray()) {
            const auto o=row.toObject()["options"].toObject();
            QCOMPARE(o["length"].toInt(),120);
            QCOMPARE(o["fps"].toInt(),60);
            QVERIFY(o["startpaused"].toBool());
            QCOMPARE(o.contains("name"),row.toObject()["path"]=="/alpha");
        }
        d.apply({edit("unlink","/alpha"),edit("remove","/alpha"),edit("unlink","/scale"),edit("remove")});
        QVERIFY(!option(d.animation({4,"/scale"})).contains("parent"));
        QCOMPARE(d.list()["count"].toInt(),1);
    }

    void transactions()
    {
        Sample fixture(raw);
        scene::Document doc(fixture.pkg);
        const auto before=doc.get({},"");
        const auto old=doc.get(4,"/origin").toObject();
        const QString nested="/effects/0/passes/0/constantshadervalues/gain ~1 ~0";
        const auto commands=Array{edit("create"),key(30,560),edit("create","/scale"),edit("create","/angles"),
                                  edit("create",nested),edit("create","/origin",{},11)};
        QVERIFY(doc.editTimeline(commands));
        const auto changed=doc.get({},"");
        auto edited=doc.get(4,"/origin").toObject();
        QVERIFY(edited.take("animation").isObject());
        QCOMPARE(edited,old);
        QCOMPARE(doc.get(4,nested+"/value").toDouble(),.5);
        QCOMPARE(doc.status()["undoCount"].toInt(),1);
        QVERIFY(!doc.editTimeline({key(30,560)}));
        QCOMPARE(doc.status()["undoCount"].toInt(),1);
        doc.undo();
        QCOMPARE(doc.get({},""),before);
        QVERIFY(!doc.dirty());
        doc.redo();
        QCOMPARE(doc.get({},""),changed);
        const auto saved=fixture.tmp.filePath("new.pkg");
        doc.save(saved);
        scene::Document reopened(saved);
        QCOMPARE(reopened.get({},""),changed);
        reopened.editTimeline({edit("remove"),edit("remove",nested)});
        QCOMPARE(reopened.get(4,"/origin").toObject(),old);
        QCOMPARE(reopened.get(4,nested).toDouble(),.5);
        reopened.undo();
        QCOMPARE(reopened.get({},""),changed);
        reopened.arrange({4},"lock");
        QVERIFY(reopened.locked(4));
        const auto locked=reopened.get({},"");
        QVERIFY_EXCEPTION_THROWN(reopened.editTimeline({edit("remove","/origin",{},11),edit("remove")}),pkg::Error);
        QCOMPARE(reopened.get({},""),locked);
    }

    void retainUnknown()
    {
        auto s=sampleData();
        auto objects=s["objects"].toArray();
        auto obj=objects[0].toObject();
        auto value=obj["origin"].toObject();
        Draft d(s);
        d.apply({edit("create"),key(20,170,0,"smooth")});
        auto a=d.animation(origin);
        auto seq=a["c0"].toArray();
        auto k=seq.at(1).toObject();
        k.insert("future",Array{5,false,"星空"});
        seq.replace(1,k);
        a.insert("c0",seq);
        auto o=option(a);
        o.insert("events",Array{Object{{"unknown",true}}});
        a.insert("options",o);
        a.insert("previewvalue","keep");
        value.insert("animation",a);
        obj.insert("origin",value);
        objects.replace(0,obj);
        s.insert("objects",objects);
        Draft merged(s);
        merged.apply({shift(5,{ref(20)})});
        const auto moved=merged.animation(origin);
        QCOMPARE(moved["c0"].toArray().at(1).toObject()["future"],k["future"]);
        QCOMPARE(moved["previewvalue"],a["previewvalue"]);
        QCOMPARE(option(moved),option(a));
        QVERIFY_EXCEPTION_THROWN(merged.apply({prop({{"length",90}})}),pkg::Error);
        o.insert("mode","unknown");
        a.insert("options",o);
        value.insert("animation",a);
        obj.insert("origin",value);
        objects.replace(0,obj);
        s.insert("objects",objects);
        Draft unknown(s);
        QVERIFY(!unknown.describe(origin)["editable"].toBool());
        QVERIFY_EXCEPTION_THROWN(unknown.apply({edit("remove")}),pkg::Error);
        QCOMPARE(unknown.animation(origin),a);
    }
};

QTEST_GUILESS_MAIN(TimelineTest)
#include "tst_timeline.moc"
