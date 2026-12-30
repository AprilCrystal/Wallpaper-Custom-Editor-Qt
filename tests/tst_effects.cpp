// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/effects.h"
#include "scene/components.h"
#include "scene/authoring.h"
#include <QJsonDocument>
#include <QtTest>

using namespace wpe;
using Obj=QJsonObject;
using Arr=QJsonArray;
#ifndef Q_MOC_RUN
namespace {
const QString A="_rt_TestA",B="_rt_TestB";
const QString shader="effects/pass";
const QString material="materials/effects/pass.json";
Obj render(const QString &from,const QString &to={})
{
    Obj p{{"material",material},{"bind",Arr{Obj{{"name",from},{"index",0}}}}};
    if (!to.isEmpty()) p.insert("target",to);
    return p;
}
Obj definition(Arr passes={render("previous",A),render(A,B),render(B)})
{
    return {{"name","Test"},{"version",1},{"passes",passes},
            {"fbos",Arr{Obj{{"name",A}},Obj{{"name",B}}}},
            {"dependencies",Arr{material,"shaders/"+shader+".vert","shaders/"+shader+".frag"}}};
}
void setup(const QString &directory,const Obj &spec,const QByteArray &suffix={})
{
    const auto root=directory+"/effects/blur/";
    QVERIFY(QDir().mkpath(root+"materials/effects"));
    QVERIFY(QDir().mkpath(root+"shaders/effects"));
    pkg::writeNewFile(root+"effect.json",QJsonDocument(spec).toJson());
    pkg::writeNewFile(root+material,R"({"passes":[{"shader":"effects/pass"}]})");
    pkg::writeNewFile(root+"shaders/"+shader+".vert","void main() {}");
    pkg::writeNewFile(root+"shaders/"+shader+".frag",QByteArray(
        R"(uniform float x; // {"material":"x","default":0.5,"range":[0,1]}
void main() {}
)")+suffix);
}
} // namespace
#endif

class EffectsTest : public QObject {
    Q_OBJECT
private slots:
    void nativeSyntax()
    {
#ifndef Q_MOC_RUN
        const QByteArray raw=R"({"str":"[] ,} ,] \"","a":[1,  ],})";
        const auto parsed=scene::effectDefinition(raw,"effect");
        QCOMPARE(parsed.value("str").toString(),"[] ,} ,] \"");
        QCOMPARE(parsed.value("a").toArray(),Arr{1});
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::json::object(raw,"scene"));
        for (auto bad : {R"({"a":[,]})",R"({"a":[1,,]})",R"({"a":,})",R"({"a":[1 2]})"})
            QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::effectDefinition(bad,"effect"));
#endif
    }

    void routes()
    {
        QCOMPARE(scene::effectRoutes(definition(),false).size(),3);
        const auto feedback=definition({render(B,A),render(A,B),render(B)});
        const auto routes=scene::effectRoutes(feedback,true);
        QVERIFY(routes[0]["inputs"][0]["history"].toBool());
        QVERIFY(!routes[1]["inputs"][0]["history"].toBool());
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::effectRoutes(feedback,false));
        const Obj copy{{"command","copy"},{"source",A},{"target",B}};
        QCOMPARE(scene::effectRoutes(definition({render("previous",A),copy,render(B)}),false).size(),3);
        auto duplicate=render(A,B);
        duplicate.insert("bind",Arr{Obj{{"name",A},{"index",0}},Obj{{"name","previous"},{"index",0}}});
        const auto invalid=[&](Arr list) {
            QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::effectRoutes(definition(list),false));
        };
        invalid({});
        invalid({render("previous",A),render(A,A),render(A)});
        invalid({render("previous",A),render("_rt_Unknown",B),render(B)});
        invalid({render("previous",A),render(A,B)});
        invalid({render("previous",A),duplicate,render(B)});
        invalid({render("previous",A),render("previous",B),render(B)});
        invalid({render("previous",A),copy,render(B),render(B)});
        invalid({render("previous",A),Obj{{"command","unknown"},{"source",A},{"target",B}},render(B)});
    }

    void bundle()
    {
        QTemporaryDir folder;
        setup(folder.path(),definition());
        scene::Document doc("Test",640,360,"#000000");
        doc.appendLayer({{"id",1},{"image","models/util/solidlayer.json"}},{});
        const auto initial=doc.get(1,"");
        const auto count=doc.assets().entries().size();
        const auto apply=[&](const QString &dir){return scene::addEffect(doc,1,dir,"blur");};
        QCOMPARE(apply(folder.path())["addedFiles"].toInt(),4);
        const auto stack=scene::effectStack(doc,1);
        const auto fx=stack["effects"][0].toObject();
        QCOMPARE(fx["routes"].toArray().size(),3);
        QCOMPARE(fx["passes"][1]["shader"].toString(),shader);
        QCOMPARE(doc.get(1,"/effects/0/passes/2/id").toInt(),5);
        const auto created=doc.get(1,"");
        scene::editEffect(doc,1,"effect_update",{{"index",0},{"pass",1},{"parameters",Obj{{"x",1}}}});
        QCOMPARE(doc.get(1,"/effects/0/passes/1/constantshadervalues/x").toInt(),1);
        doc.undo();
        QCOMPARE(doc.get(1,""),created);
        QTemporaryDir other;
        setup(other.path(),definition(),"// other");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(other.path()));
        QCOMPARE(doc.get(1,""),created);
        QCOMPARE(apply(folder.path())["addedFiles"].toInt(),0);
        doc.undo();
        doc.undo();
        QCOMPARE(doc.get(1,""),initial);
        QCOMPARE(doc.assets().entries().size(),count);
        doc.redo();
        QCOMPARE(scene::effectStack(doc,1),stack);
    }

    void unsafeBundle()
    {
        scene::Document doc("Test",640,360,"#000000");
        doc.appendLayer({{"id",1},{"image","models/util/solidlayer.json"}},{});
        const auto initial=doc.status();
        for (const auto &dep : {"../asset.json","materials/effects/pass.json","shaders/effects/unlisted.frag"}) {
            auto spec=definition();
            auto deps=spec["dependencies"].toArray();
            deps.append(dep);
            spec.insert("dependencies",deps);
            QTemporaryDir folder;
            setup(folder.path(),spec);
            QVERIFY(scene::effectTemplates(folder.path()).isEmpty());
            QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::addEffect(doc,1,folder.path(),"blur"));
        }
        QTemporaryDir linked;
        setup(linked.path(),definition(),"#include \"../unknown.h\"\n");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::addEffect(doc,1,linked.path(),"blur"));
        QCOMPARE(doc.status(),initial);
    }

    void nativeTextureFormats()
    {
        QImage image(3,5,QImage::Format_RGBA8888);
        image.fill(QColor(45,114,82,234));
        for (bool normal : {false,true}) {
            const auto data=scene::effectTexture(image,normal);
            QCOMPARE(int(data[18]),normal ? 8 : 0);
            QCOMPARE(int(data[22]),0);
        }
        QCOMPARE(int(scene::maskTexture(image)[22]),2);
    }
};
QTEST_GUILESS_MAIN(EffectsTest)
#include "tst_effects.moc"
