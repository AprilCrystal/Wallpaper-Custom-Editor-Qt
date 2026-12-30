// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/effects.h"
#include "scene/effectprogram.h"
#include "scene/components.h"
#include "scene/authoring.h"
#include "scene/audio.h"
#include "audioinputfixture.h"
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
    void audioSource()
    {
        scene::Document doc("Data",640,360,"#000000");
        const Obj extra{{"script","function retained() {}"},{"value","other"}};
        const Obj pass{{"id",4},{"textures",Arr{"keep",QJsonValue::Null,extra}},{"other",extra},
                       {"combos",Obj{{"SOURCE",0},{"EXTRA",4}}}};
        audiofixture::add(doc,pass);
        doc.appendAsset("materials/bad.tex","invalid");
        const auto start=doc.status();
        const auto count=doc.assets().entries().size();
        auto apply=[&](Obj args) {
            args.insert("index",0);
            scene::editEffect(doc,1,"effect_audio_source",args);
        };
        auto input=[&](){return scene::effectStack(doc,1)["effects"][0]["passes"][0]["audioInput"].toObject();};
        auto state=[&](){return scene::audio::inspect(doc)["consumers"][0]["state"].toString();};
        auto read=[&](){return doc.get(1,"/effects/0/passes/0").toObject();};
        QCOMPARE(input().value("binding").toString(),"unassigned");
        QCOMPARE(state(),"external-requested");
        const Obj change{{"index",0},{"combos",Obj{{"SOURCE",0}}}};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::editEffect(doc,1,"effect_update",change));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::editEffects(doc,1,Arr{Obj{{"index",0},{"visible",false}},change}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply({{"mode","external"}}));
        for (auto name : {"materials/bad.tex","materials/missing.tex","materials/../test.tex","../outside.tex"})
            QVERIFY_THROWS_EXCEPTION(pkg::Error,apply({{"mode","external"},{"texture",name}}));
        const auto tex="materials/meters.tex";
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply({{"mode","clear"},{"texture",tex}}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply({{"mode","external"},{"texture",tex},{"path","img.png"}}));
        QCOMPARE(doc.status(),start);
        QTemporaryDir dir;
        const auto path=dir.filePath("buffer.png");
        QImage data(32,1,QImage::Format_RGBA8888);
        data.fill(QColor(100,0,200,0));
        QVERIFY(data.save(path));
        const Obj fromImage{{"mode","external"},{"path",path}};
        apply(fromImage);
        const auto bound=input();
        QCOMPARE(bound.value("binding").toString(),"project");
        QCOMPARE(state(),"external-bound");
        QVERIFY(bound.value("overridden").toBool());
        QVERIFY(bound.value("entry").toString().startsWith("materials/wpe_audio/"));
        QCOMPARE(read().value("textures").toArray(),(Arr{"keep",bound.value("texture"),extra}));
        QCOMPARE(read().value("other").toObject(),extra);
        scene::Document orphan("Missing",640,360,"#000000");
        audiofixture::add(orphan,read());
        const auto assets=orphan.assets().entries().size();
        scene::editEffect(orphan,1,"effect_audio_source",{{"index",0},{"mode","external"},{"path",path}});
        QCOMPARE(orphan.assets().entries().size(),assets+1);
        QCOMPARE(orphan.get(1,"/effects/0/passes/0").toObject(),read());
        orphan.undo();
        QCOMPARE(orphan.assets().entries().size(),assets);
        orphan.redo();
        QCOMPARE(orphan.assets().entries().size(),assets+1);
        QCOMPARE(read().value("combos")["EXTRA"].toInt(),4);
        QCOMPARE(read().value("combos")["HasExternalAudioBuffer"].toInt(),1);
        QCOMPARE(doc.assets().entries().size(),count+1);
        const auto stamp=doc.revision();
        apply(fromImage);
        QCOMPARE(doc.revision(),stamp);
        doc.undo();
        QCOMPARE(doc.assets().entries().size(),count);
        QCOMPARE(read(),pass);
        doc.redo();
        QCOMPARE(input(),bound);
        apply({{"mode","internal"}});
        QCOMPARE(input().value("mode").toString(),"internal");
        QCOMPARE(input().value("texture"),bound.value("texture"));
        apply({{"mode","external"}});
        QCOMPARE(input(),bound);
        apply({{"mode","external"},{"texture",tex}});
        QCOMPARE(input().value("texture").toString(),"meters");
        apply({{"mode","clear"}});
        QCOMPARE(input().value("binding").toString(),"unassigned");
        QCOMPARE(input().value("mode").toString(),"internal");
        QVERIFY(!read().value("combos").toObject().contains("HasExternalAudioBuffer"));
        QCOMPARE(read().value("textures"),pass.value("textures"));
        QCOMPARE(doc.assets().entries().size(),count+1);
        doc.arrange({1},"lock");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,apply(fromImage));
    }

    void audioSourceProtection()
    {
        const Obj select{{"index",0},{"mode","external"},{"texture","materials/meters.tex"}};
        const Obj change{{"index",0},{"combos",Obj{{"SOURCE",1}}}};
        const Obj controlled{{"value","meters"},{"user","data"}};
        const Obj scripted{{"value",1},{"script","protected"}};
        for (const auto &bad : {Obj{{"textures",Arr{QJsonValue::Null,controlled}}},
                                Obj{{"textures",Arr{QJsonValue::Null,"_rt_source"}}},
                                Obj{{"combos",Obj{{"SOURCE",scripted}}}},
                                Obj{{"combos",Obj{{"HasExternalAudioBuffer",scripted}}}},
                                Obj{{"textures",controlled}},Obj{}}) {
            scene::Document doc("Protected",640,360,"#000000");
            audiofixture::add(doc,bad,{},bad.isEmpty());
            const auto info=scene::effectStack(doc,1)["effects"][0]["passes"][0]["audioInput"].toObject();
            QVERIFY(!info.isEmpty() && !info.value("editable").toBool());
            const auto original=doc.status();
            QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::editEffect(doc,1,"effect_audio_source",select));
            QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::editEffect(doc,1,"effect_update",change));
            QCOMPARE(doc.status(),original);
        }
        scene::Document plain("Plain",640,360,"#000000");
        audiofixture::add(plain,{},{},false,false);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,scene::editEffect(plain,1,"effect_audio_source",select));
        scene::editEffect(plain,1,"effect_update",change);
        scene::Document fallback("Default",640,360,"#000000");
        audiofixture::add(fallback,{},{{"textures",Arr{QJsonValue::Null,"meters"}}});
        scene::editEffect(fallback,1,"effect_audio_source",{{"index",0},{"mode","external"}});
        const auto input=scene::effectStack(fallback,1)["effects"][0]["passes"][0]["audioInput"].toObject();
        QCOMPARE(input.value("entry").toString(),"materials/meters.tex");
        QVERIFY(!input.value("overridden").toBool());
        QVERIFY(!fallback.get(1,"/effects/0/passes/0").toObject().contains("textures"));
    }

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

    void authoring()
    {
        using namespace scene::program;
        scene::Document doc("Graph",640,360,"#000000");
        doc.appendLayer({{"id",1},{"image","models/util/solidlayer.json"}},{});
        const auto initial=doc.status();
        const auto assets=doc.assets().entries().size();
        auto gain=stage("gain","a"),invert=stage("negative","b"),mix=stage("mix","c");
        gain.insert("scale",2);
        mix.insert("inputs",Arr{"last","a"});
        const Obj graph{{"name","混合"},{"passes",Arr{gain,invert,mix}}};
        const auto checked=build(doc,1,graph,-1,{},true);
        QCOMPARE(doc.status(),initial);
        QCOMPARE(checked["newFiles"].toInt(),11);
        const auto created=build(doc,1,graph);
        QCOMPARE(created["file"],checked["file"]);
        QCOMPARE(doc.assets().entries().size(),assets+11);
        const auto state=inspect(doc,1,0);
        QCOMPARE(state["program"].toObject(),graph);
        QCOMPARE(state["expected"],created["expected"]);
        const auto stack=scene::effectStack(doc,1);
        const auto fx=stack["effects"][0].toObject();
        QCOMPARE(fx["routes"][2]["inputs"][1]["name"],fx["fbos"][0]["name"]);
        QCOMPARE(fx["passes"][0]["parameters"]["gain"].toDouble(),1.0);
        QCOMPARE(fx["passes"][2]["parameters"]["ratio"].toDouble(),0.5);
        const auto rev=doc.revision();
        QVERIFY(!build(doc,1,graph,0,state["expected"].toString())["changed"].toBool());
        QCOMPARE(doc.revision(),rev);
        doc.undo();
        QCOMPARE(doc.assets().entries().size(),assets);
        doc.redo();
        QCOMPARE(scene::effectStack(doc,1),stack);
        QCOMPARE(build(doc,1,graph)["newFiles"].toInt(),0);
        const auto other=doc.get(1,"/effects/1");
        scene::editEffect(doc,1,"effect_update",{{"index",0},{"parameters",Obj{{"gain",0.2}}}});
        const auto old=doc.get(1,"/effects/0/passes/0");
        auto changed=graph;
        changed.insert("passes",Arr{invert,gain,mix});
        QVERIFY_THROWS_EXCEPTION(pkg::Error,build(doc,1,changed,0,state["expected"].toString()));
        const auto now=inspect(doc,1,0)["expected"].toString();
        auto mutation=gain;
        mutation.insert("fragment",mutation["fragment"].toString().replace("gain","contrast"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,build(doc,1,Obj{{"name","t"},{"passes",Arr{mutation,invert,mix}}},0,now));
        const auto written=build(doc,1,changed,0,now);
        QVERIFY(written["file"]!=created["file"]);
        QCOMPARE(doc.get(1,"/effects/0/passes/1"),old);
        QCOMPARE(doc.get(1,"/effects/1"),other);
        doc.undo();
        QCOMPARE(inspect(doc,1,0)["expected"].toString(),now);
        doc.redo();
        QCOMPARE(inspect(doc,1,0)["program"].toObject(),changed);
        QTemporaryDir folder;
        const auto path=folder.filePath("saved.pkg");
        doc.save(path);
        scene::Document reopen(path);
        QCOMPARE(inspect(reopen,1,0),inspect(doc,1,0));
        QCOMPARE(inspect(reopen,1,1),inspect(doc,1,1));
        doc.arrange({1},"lock");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,build(doc,1,graph));
    }

    void customIntegrity()
    {
        using namespace scene::program;
        scene::Document doc("Guard",640,360,"#000000");
        doc.appendLayer({{"id",1},{"image","models/util/solidlayer.json"}},{});
        auto gain=stage("gain","a"),mix=stage("mix","b");
        const auto initial=doc.status();
        auto bad=[&](Arr stages) {
            QVERIFY_THROWS_EXCEPTION(pkg::Error,build(doc,1,Obj{{"name","Bad"},{"passes",stages}}));
        };
        bad({});
        bad({gain,gain});
        bad({stage("gain","last")});
        bad({stage("gain","../a")});
        for (auto item : {Arr{"a"},Arr{"b","source"},Arr{"source","a"},Arr{"last","tex:materials/no.tex"}}) {
            auto node=mix;
            node.insert("inputs",item);
            bad({node,gain});
        }
        auto node=mix;
        // On the first pass "last" and "source" mean the same image.
        // Reading that image from two distinct sampler slots is legal.
        const auto routed=scene::program::check({{"name","dual"},{"passes",Arr{mix}}},{});
        QCOMPARE(routed["routes"][0]["inputs"].toArray().size(),2);
        node.insert("inputs",Arr{"source","source"});
        bad({gain,node}); // Dead first output
        node.insert("scale",2);
        bad({node});
        const auto src=gain.value("fragment").toString();
        for (const auto &code : QStringList{src+"}", "#include \"invalid.h\"\n"+src,src+"/*",QString(70000,' ')+src,
                QString(src).replace("g_Texture0","g_Texture4"),QString(src).replace("v_Uv","v_Other"),
                QString(src).replace("pixel.rgb","vec3(1.0)"),QString(src).replace("void main","void helper"),QString(src).replace("gl_FragColor","tmp")}) {
            auto altered=gain;
            altered.insert("fragment",code);
            bad({altered});
        }
        QCOMPARE(doc.status(),initial);
        const auto spec=inspect(doc,1)["program"].toObject();
        auto report=build(doc,1,spec,-1,{},true);
        doc.appendAsset(report["file"].toString(),"{}");
        auto prior=doc.status();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,build(doc,1,spec));
        QCOMPARE(doc.status(),prior);
        doc.undo();
        build(doc,1,spec);
        auto layer=doc.get(1,"/effects/0").toObject();
        auto state=layer["passes"][0].toObject();
        state.insert("unknown",42);
        const Obj binding{{"value",0.7},{"user","gain"},{"script","function update(v){ return v; }"}};
        state.insert("constantshadervalues",Obj{{"gain",binding}});
        layer.insert("passes",Arr{state});
        layer.insert("unknown","abc");
        doc.editComponent(1,"effects",Arr{layer});
        const auto expected=inspect(doc,1,0)["expected"].toString();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,build(doc,1,Obj{{"name","t"},{"passes",Arr{gain}}},0,expected));
        build(doc,1,Obj{{"name","renamed"},{"passes",spec["passes"]}},0,expected);
        QCOMPARE(doc.get(1,"/effects/0/passes/0").toObject(),state);
        QCOMPARE(doc.get(1,"/effects/0/unknown").toString(),"abc");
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
