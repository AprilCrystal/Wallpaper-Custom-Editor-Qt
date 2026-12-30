// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigfixture.h"
#include "scene/rigbuild.h"
#include "scene/assets.h"
#include "scene/authoring.h"
#include <QtTest>
#include <QtEndian>

using namespace wpe;
using namespace wpe::scene::rig;

class RigTest final : public QObject {
    Q_OBJECT
private slots:
    void geometryAndMotion()
    {
        auto bytes=rigfixture::model();
        auto m=Model::read(bytes);
        QCOMPARE(m.bones.size(),2);
        QCOMPARE(m.bones[1].name,"Tip");
        QCOMPARE(m.count,3);
        QCOMPARE(m.indices,QList<quint16>({0,1,2}));
        QCOMPARE(m.clips.size(),2);
        QCOMPARE(m.pose().joints[1].map(QVector3D()),QVector3D(20,0,0));
        const auto tip=m.vertex(2);
        QCOMPARE(m.pose().deform(tip),QVector3D(32,32,0));
        QCOMPARE(m.pose(45,2).deform(tip),QVector3D(38,32,0));
        QCOMPARE(m.pose(45,2).deform(m.vertex(0)),QVector3D(-30,-32,0));
        QCOMPARE(m.bytes,bytes);
        m.assign(2,{0,1,0,0},{.25f,.75f,0,0});
        QCOMPARE(m.pose(46,2).deform(m.vertex(2)),QVector3D(37,32,0));
        m.moveBind(1,22,12,true);
        QCOMPARE(m.pose(46,2).deform(m.vertex(2)),QVector3D(37,32,0));
        m.setModes({{45,"mirror"},{46,"loop"}});
        QCOMPARE(m.clip(45).mode,"mirror");
        QCOMPARE(m.clip(46).mode,"loop");
        m.setModes({{46,"single"}});
        QCOMPARE(m.bytes.size(),bytes.size()+2);
        QCOMPARE(m.clip(46).events,1);
        QCOMPARE(m.bytes.right(9),bytes.right(9));
        QCOMPARE(Model::read(m.bytes).pose(45,1).deform(m.vertex(1)),QVector3D(35,-32,0));
    }

    void isolateAndUndo()
    {
        scene::Document doc("Mesh",64,64,"#000000");
        rigfixture::append(doc);
        auto before=Draft::open(doc,10);
        auto original=doc.get(10,"");
        const auto other=doc.get(11,"");
        const auto n=doc.assets().entries().size();
        const QJsonArray steps{
            QJsonObject{{"op","vertex"},{"index",2},{"x",24}},
            QJsonObject{{"op","frame"},{"clip",45},{"bone",1},{"frame",2},{"y",60},{"angle",90}},
            QJsonObject{{"op","tween"},{"clip",45},{"bone",1},{"frame",0},{"end",2},{"easing","smooth"}},
            QJsonObject{{"op","weights"},{"index",2},{"influences",QJsonArray{
                QJsonObject{{"bone",0},{"weight",.6}},QJsonObject{{"bone",1},{"weight",.2}}}}},
            QJsonObject{{"op","clip"},{"clip",45},{"mode","mirror"},{"fps",24}},
            QJsonObject{{"op","play"},{"instance",90},{"rate",2},{"blend",.65},{"additive",true}}};
        auto report=edit(doc,10,{},steps,before.expected,true);
        QVERIFY(report.value("wouldChange").toBool());
        QVERIFY(!report.value("changed").toBool());
        QCOMPARE(doc.assets().entries().size(),n);
        QCOMPARE(doc.get(10,""),original);
        report=edit(doc,10,{},steps,before.expected);
        QCOMPARE(report.value("newFiles").toInt(),2);
        auto after=Draft::open(doc,10);
        QCOMPARE(doc.get(11,""),other);
        QVERIFY(before.image!=after.image);
        QVERIFY(after.descriptor.contains("\"extra\" : 3.2300"));
        QCOMPARE(Draft::open(doc,11).model.bytes,before.model.bytes);
        QCOMPARE(after.model.vertex(2).point.x(),24.f);
        QCOMPARE(after.model.vertex(2).weights[0],.75f);
        const auto &c=after.model.clip(45);
        QCOMPARE(after.model.fps(c),24.f);
        QCOMPARE(after.model.sample(c,1,1)[1],30.f);
        QCOMPARE(qRadiansToDegrees(after.model.sample(c,1,1)[5]),45.f);
        QCOMPARE(after.model.sample(c,0,2),before.model.sample(before.model.clip(45),0,2));
        QCOMPARE(doc.get(10,"/animationlayers/0/rate/value").toInt(),2);
        QCOMPARE(doc.get(10,"/animationlayers/0/rate/user").toString(),"speed");
        QCOMPARE(doc.get(10,"/animationlayers/0/rate/script").toString(),"keep()");
        QCOMPARE(doc.get(10,"/animationlayers/0/future").toString(),"keep");
        QVERIFY_EXCEPTION_THROWN(edit(doc,10,{},steps,before.expected),pkg::Error);
        doc.undo();
        QCOMPARE(doc.get(10,""),original);
        QCOMPARE(doc.assets().entries().size(),n);
        doc.redo();
        QCOMPARE(Draft::open(doc,10).info(),after.info());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto pkg=dir.filePath("copy.pkg");
        doc.save(pkg);
        scene::Document reopened(pkg);
        QCOMPARE(Draft::open(reopened,10).info(),after.info());
        QCOMPARE(reopened.get(11,""),other);
        QCOMPARE(Draft::open(reopened,11).model.bytes,before.model.bytes);
    }

    void brushAndInstances()
    {
        scene::Document doc("Brush",64,64,"#000000");
        rigfixture::append(doc);
        auto draft=Draft::open(doc,11);
        const QJsonObject a{{"x",32},{"y",-45}}, b{{"x",32},{"y",45}};
        const QJsonObject line{{"op","paint"},{"bone",0},{"radius",20},{"strength",.75},
                               {"points",QJsonArray{a,b,a,b}}};
        const QJsonObject attach{{"op","attach"},{"clip",46},{"name","Travel"}};
        draft.apply({line,attach});
        QCOMPARE(draft.instances.size(),1);
        for (int i : {1,2}) {
            auto v=draft.model.vertex(i);
            QCOMPARE(v.weights[0],.25f);
            QCOMPARE(v.weights[1],.75f);
            QCOMPARE(v.bones[1],0);
        }
        QCOMPARE(draft.model.vertex(0).weights[0],1.f);
        const int id=draft.instances.first().toObject().value("id").toInt();
        QCOMPARE(id,91);
        edit(doc,11,{},QJsonArray{line,attach});
        auto state=Draft::open(doc,11);
        QCOMPARE(state.instances,draft.instances);
        QCOMPARE(state.model.bytes,draft.model.bytes);
        edit(doc,11,{},QJsonArray{QJsonObject{{"op","detach"},{"instance",id}}});
        QVERIFY(Draft::open(doc,11).instances.isEmpty());
        doc.undo();
        QCOMPARE(Draft::open(doc,11).instances,draft.instances);
        doc.undo();
        QVERIFY(!doc.get(11,"").toObject().contains("animationlayers"));
    }

    void atomicRejection()
    {
        scene::Document doc("Reject",64,64,"#000000");
        rigfixture::append(doc);
        auto draft=Draft::open(doc,10);
        const auto signature=draft.expected;
        const auto data=draft.model.bytes;
        const auto revision=doc.revision();
        const QJsonObject move{{"op","vertex"},{"index",0},{"x",2}};
        const QJsonObject owner{{"bone",0},{"weight",1}};
        const QList<QJsonObject> invalid{
            {{"op","vertex"},{"index",3},{"x",1}},
            {{"op","vertex"},{"index",2},{"x","NaN"}},
            {{"op","weights"},{"index",1},{"influences",QJsonArray{owner,owner}}},
            {{"op","weights"},{"index",2},{"influences",QJsonArray{QJsonObject{{"bone",1},{"weight",0}}}}},
            {{"op","frame"},{"clip",45},{"frame",3},{"bone",1},{"scaleY",1}},
            {{"op","clip"},{"clip",45},{"mode","infinite"}},
            {{"op","bind"},{"bone",2},{"x",3}},
            {{"op","paint"},{"bone",0},{"radius",1},{"strength",1},{"points",QJsonArray{}}},
            {{"op","play"},{"instance",90},{"rate",34}},
            {{"op","detach"},{"instance",99}},
            {{"op","attach"},{"clip",88}},
            {{"op","tween"},{"clip",45},{"bone",1},{"frame",1},{"end",2}},
            {{"op","frame"},{"clip",45},{"frame",1},{"bone",1},{"positionX",1}}};
        for (const auto &step : invalid) {
            const QJsonArray batch{move,step};
            QVERIFY_EXCEPTION_THROWN(draft.apply(batch),pkg::Error);
            QCOMPARE(draft.model.bytes,data);
            QVERIFY_EXCEPTION_THROWN(edit(doc,10,{},batch),pkg::Error);
            QCOMPARE(doc.revision(),revision);
            QCOMPARE(Draft::open(doc,10).expected,signature);
        }
        QVERIFY_EXCEPTION_THROWN(draft.mesh(4,1,0),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(draft.pose(45,-1),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(draft.mesh(0,4097,0),pkg::Error);
        const QJsonArray same{QJsonObject{{"op","vertex"},{"index",2},{"x",32}}};
        QVERIFY(!edit(doc,10,{},same).value("changed").toBool());
        QCOMPARE(doc.revision(),revision);
    }

    void buildFromImage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        scene::Document doc("Mesh",256,128,"#000000");
        QImage input(120,80,QImage::Format_RGBA8888);
        input.fill(Qt::white);
        const auto img=dir.filePath("Texture.png");
        QVERIFY(input.save(img));
        scene::importImage(doc,img);
        const auto origin=doc.get(1,"").toObject();
        const auto source=Source::open(doc,1);
        QCOMPARE(source.size,input.size());
        QCOMPARE(source.shader,"genericimage4");
        auto b=origin;
        b.insert("id",2);
        doc.appendLayer(b,{});
        auto skin=Source::open(doc,1);
        const QJsonObject root{{"name","固定点"},{"x",-60},{"y",0}};
        const QJsonObject tip{{"x",60},{"y",0}};
        const QJsonObject elbow{{"x",20},{"y",-25},{"parent",0}};
        const QJsonObject options{{"columns",4},{"rows",2},{"bones",QJsonArray{root,tip}},
            {"motions",QJsonArray{QJsonObject{{"name","展开"},{"lastFrame",4},{"fps",30}},
                                  QJsonObject{{"name","返回"},{"mode","mirror"},{"lastFrame",8}}}}};
        auto test=skin.build(options);
        QCOMPARE(test.model.count,15);
        QCOMPARE(test.model.indices.size(),48);
        QCOMPARE(test.model.vertex(0).uv,QVector2D(0,1));
        QCOMPARE(test.model.vertex(14).uv,QVector2D(1,0));
        QCOMPARE(test.model.vertex(9).bones[0],1);
        QCOMPARE(test.model.vertex(9).weights[0],1.f);
        QCOMPARE(test.model.vertex(7).weights[0],.5f);
        QCOMPARE(test.model.vertex(7).weights[1],.5f);
        QCOMPARE(test.model.bones[1].parent,0);
        QCOMPARE(test.model.bind(1)(0,3),120.f);
        QCOMPARE(test.model.pose(2,8).deform(test.model.vertex(7)),QVector3D());
        QCOMPARE(test.model.clips.at(1).mode,"mirror");
        QCOMPARE(test.instances.first().toObject()["id"].toInteger(),3);
        auto variant=options;
        variant.insert("play",false);
        variant.insert("bones",QJsonArray{root,tip,elbow});
        variant.insert("binding","rigid");
        auto fork=skin.build(variant);
        QCOMPARE(fork.model.bones[2].parent,0);
        QCOMPARE(fork.model.bind(2)(0,3),80.f);
        QVERIFY(fork.instances.isEmpty());
        for (int i=0;i<fork.model.count;++i)
            QCOMPARE(fork.model.vertex(i).weights[0],1.f);

        const QJsonArray edits{QJsonObject{{"op","frame"},{"bone",1},{"clip",1},{"frame",4},{"y",32}},
                              QJsonObject{{"op","tween"},{"bone",1},{"clip",1},{"frame",0},{"end",4}}};
        QVERIFY_EXCEPTION_THROWN(create(doc,1,options,edits,source.signature),pkg::Error);
        const auto count=doc.assets().entries().size();
        const auto check=create(doc,1,options,edits,skin.signature,true);
        QCOMPARE(check["newFiles"].toInt(),2);
        QCOMPARE(doc.assets().entries().size(),count);
        auto result=create(doc,1,options,edits,skin.signature);
        QCOMPARE(check["sha256"],result["sha256"]);
        QCOMPARE(doc.get(2,"").toObject(),b);
        QCOMPARE(doc.assets().entries().size(),count+2);
        auto draft=Draft::open(doc,1);
        QCOMPARE(draft.model.pose(1,2).deform(draft.model.vertex(7)),QVector3D(0,8,0));
        QVERIFY_EXCEPTION_THROWN(create(doc,1,options),pkg::Error);
        scene::AssetCatalog(doc).requireNativeRigs();
        doc.undo();
        QCOMPARE(doc.get(1,"").toObject(),origin);
        QCOMPARE(doc.assets().entries().size(),count);
        doc.redo();
        const auto name=dir.filePath("out.pkg");
        doc.save(name);
        scene::Document reopened(name);
        QCOMPARE(reopened.get(2,"").toObject(),b);
        QCOMPARE(Draft::open(reopened,1).info(),draft.info());
        QCOMPARE(Source::open(reopened,2).pixels.convertToFormat(input.format()),input);
    }

    void refuseBadRecipe()
    {
        Source src;
        src.material="materials/body.json";
        src.size=QSize(130,50);
        src.nextId=7;
        QJsonObject joint{{"x",0},{"y",0}};
        const QJsonArray bones{joint};
        const QJsonObject args{{"bones",bones}};
        QVERIFY_EXCEPTION_THROWN(src.build({}),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(src.build({{"bones",QJsonArray{QJsonObject{{"x",1}}}}}),pkg::Error);
        auto branch=joint;
        branch.insert("parent",1);
        QVERIFY_EXCEPTION_THROWN(src.build({{"bones",QJsonArray{joint,branch}}}),pkg::Error);
        branch.insert("parent",-1);
        QVERIFY_EXCEPTION_THROWN(src.build({{"bones",QJsonArray{joint,branch}}}),pkg::Error);
        for (auto key : {"columns","rows","unsupported"}) {
            auto bad=args;
            bad.insert(key,129);
            QVERIFY_EXCEPTION_THROWN(src.build(bad),pkg::Error);
        }
        auto many=args;
        QJsonArray tooMany;
        for (int i=0;i<64;++i) tooMany.append(joint);
        many.insert("bones",tooMany);
        many.insert("motions",QJsonArray{QJsonObject{{"lastFrame",36000}}});
        QVERIFY_EXCEPTION_THROWN(src.build(many),pkg::Error);
        auto dense=args;
        dense.insert("columns",128);
        dense.insert("rows",128);
        const auto grid=src.build(dense);
        QCOMPARE(grid.model.count,129*129);
        QCOMPARE(grid.model.indices.size(),128*128*6);
        QCOMPARE(grid.model.vertex(grid.model.count-1).point,QVector3D(65,25,0));
    }

    void nativePreflight()
    {
        scene::Document doc("Mesh",64,64,"#000000");
        rigfixture::append(doc);
        scene::AssetCatalog catalog(doc);
        // Preserve the native player's ability to handle other MDL versions.
        QCOMPARE(catalog.rigCheck()["instances"].toInt(),0);
        edit(doc,10,{},{QJsonObject{{"op","vertex"},{"index",2},{"x",24}}});
        const auto bad=catalog.check()["rigCheck"].toObject();
        QVERIFY(!bad["ready"].toBool());
        QCOMPARE(bad["id"].toInteger(),10);
        QCOMPARE(bad["path"].toString(),"materials/body.tex");
        QVERIFY_EXCEPTION_THROWN(catalog.requireNativeRigs(),pkg::Error);
        QVERIFY(catalog.rigCheck(11)["ready"].toBool());
        QImage pixels(64,64,QImage::Format_RGBA8888);
        pixels.fill(Qt::white);
        doc.appendAsset("materials/body.tex",scene::effectTexture(pixels,false));
        catalog.requireNativeRigs();
        QCOMPARE(catalog.rigCheck()["models"].toInt(),1);
        doc.appendLayer({{"id",2147483646},{"image","models/body.json"}},{});
        // Exhausted IDs prevent attaching another instance, not inspection.
        catalog.requireNativeRigs();
        QVERIFY_EXCEPTION_THROWN(edit(doc,10,{},{QJsonObject{{"op","attach"},{"clip",45}}}),pkg::Error);
        doc.appendLayer({{"id",12},{"image","models/wpe_rigs/bad.json"}},
                        {{"models/wpe_rigs/bad.json",R"({"puppet":"models/wpe_rigs/missing.mdl"})"}});
        QCOMPARE(catalog.rigCheck()["id"].toInteger(),12);
        QVERIFY_EXCEPTION_THROWN(catalog.requireNativeRigs(),pkg::Error);
    }

    void boundedRead()
    {
        const auto bytes=rigfixture::model();
        const auto m=Model::read(bytes);
        for (int i=0;i<bytes.size();++i)
            QVERIFY_EXCEPTION_THROWN(Model::read(bytes.left(i)),pkg::Error);
        const auto reject=[&](int offset,quint32 bits) {
            auto bad=bytes;
            qToLittleEndian(bits,bad.data()+offset);
            QVERIFY_EXCEPTION_THROWN(Model::read(bad),pkg::Error);
        };
        reject(9,0);
        reject(m.vertexStart-4,0xffffffff);
        reject(m.vertexStart,0x7f800000);
        reject(m.vertexStart+40,2);
        reject(m.vertexStart+56,0);
        reject(m.vertexStart+80*3+4,3);
        reject(m.endFields.first(),bytes.size()+10);
        reject(m.bones[1].matrix-8,1);
        reject(m.bones[1].matrix,0);
        reject(m.clips[0].fpsOffset,0);
        reject(m.clips[0].tracks[0]-4,36);
        reject(m.clips[0].tracks[0],0xffc00000);
        QVERIFY_EXCEPTION_THROWN(m.pose(45,3),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(m.pose(1,0),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(m.vertex(-1),pkg::Error);
        QVERIFY_EXCEPTION_THROWN(m.vertex(3),pkg::Error);
    }
};

QTEST_GUILESS_MAIN(RigTest)
#include "tst_rig.moc"
