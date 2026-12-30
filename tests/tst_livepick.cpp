// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "preview/layout.h"
#include "preview/blend.h"
#include "preview/posematch.h"
#include <QPainter>
#include <QTest>
#include <cmath>

using namespace wpe;

namespace {
using Obj=QJsonObject;
QImage texture()
{
    QImage image(120,88,QImage::Format_RGBA8888);
    QPainter painter(&image);
    for (int y=0;y<11;++y) for (int x=0;x<15;++x)
        painter.fillRect(x*8,y*8,8,8,QColor(45+(y*29+x*33)%200,45+(y*15+x*13)%200,45+(y*83+x*11)%200));
    return image;
}

Layout sample(bool changesShape=true,bool parent=false)
{
    const Obj scripted{{"value","164 180 0"},{"script","ignored"}};
    Obj target{{"image","object"},{"origin",scripted},{"id",1},{"size","120 88"}};
    Obj transform{{"value","1 1 1"},{"animation",Obj{}}};
    if (changesShape) target.insert("scale",transform);
    QJsonArray objects;
    if (parent) {
        target.remove("scale");
        target.insert("parent",3);
        target.insert("origin","0 0 0");
        objects.append(Obj{{"id",3},{"scale",transform},{"origin",scripted}});
    }
    objects.append(target);
    objects.append(Obj{{"image","cover"},{"origin","404 180 0"},{"size","80 150"},{"id",2},{"visible",false}});
    const Obj ortho{{"width",640},{"height",360}};
    auto scene=Layout::from(Obj{{"objects",objects},{"general",Obj{{"orthogonalprojection",ortho}}}});
    scene.cacheImage(1,texture());
    QImage red(1,1,QImage::Format_RGBA8888);
    red.fill(Qt::red);
    scene.cacheImage(2,red);
    return scene;
}
QImage paint(const Layout &layout,const QTransform &pose,QSize size)
{
    QImage frame(size,QImage::Format_RGB32);
    frame.fill(Qt::black);
    QPainter p(&frame);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.scale(size.width()/640.,size.height()/360.);
    const auto base=p.transform();
    p.setTransform(pose*base);
    p.drawImage(layout.at(1).rect,layout.at(1).proxy);
    const auto &front=layout.at(2);
    if (front.visible) {
        p.setTransform(front.imageMatrix()*base);
        p.drawImage(front.rect,front.proxy);
    }
    p.end();
    return frame;
}
} // namespace

class LivePickTest final : public QObject {
    Q_OBJECT
private slots:
    void affine_data()
    {
        QTest::addColumn<double>("angle");
        QTest::addColumn<double>("sx");
        QTest::addColumn<double>("sy");
        QTest::addColumn<QSize>("size");
        QTest::newRow("nonuniform")<<-23.0<<1.25<<.8<<QSize(640,360);
        QTest::newRow("reflected")<<31.0<<-1.2<<.95<<QSize(960,540);
        QTest::newRow("reverse")<<-122.0<<.95<<-1.3<<QSize(800,450);
        QTest::newRow("portrait")<<90.0<<1.0<<1.0<<QSize(480,270);
    }
    void affine()
    {
        QFETCH(double,angle);
        QFETCH(double,sx);
        QFETCH(double,sy);
        QFETCH(QSize,size);
        for (bool parent : {false,true}) {
            auto layout=sample(true,parent);
            auto &layer=layout.at(1);
            QVERIFY(layer.dynamicShape);
            const auto before=layer.world;
            QTransform pose;
            pose.translate(404,174);
            pose.rotate(angle);
            pose.scale(sx,sy);
            const auto frame=paint(layout,pose,size);
            for (const auto &pos : {QPointF{},QPointF(-42,18),QPointF(40,-15)}) {
                auto hits=layout.hits(pose.map(pos),frame);
                QVERIFY(!hits.limited);
                const auto &hit=hits.primary;
                QVERIFY(hit.id && *hit.id==1 && hit.matched);
                QVERIFY(hit.agreement>=.64);
                QCOMPARE(hit.json()["matrix"].toArray().size(),6);
                const auto estimated=layer.imageMatrix()*hit.correction;
                for (const auto &pt : QPolygonF(layer.rect))
                    QVERIFY2(QLineF(estimated.map(pt),pose.map(pt)).length()<3,"selection corner drift");
                QCOMPARE(hit.json(),layout.hits(pose.map(pos),frame).primary.json());
            }
            QVERIFY(!layout.hits(pose.map(QPointF(68,0)),frame).primary.id);
            QCOMPARE(layer.world,before);
            QCOMPARE(layer.anchor(),QPointF(164,180));
        }
    }

    void occlusion()
    {
        auto scene=sample(false);
        auto &front=scene.layers[scene.index.value(2)];
        front.pose.visible=true;
        scene.update();
        auto pose=QTransform::fromTranslate(404,180);
        auto frame=paint(scene,pose,scene.size);
        auto hits=scene.hits({404,180},frame);
        QVERIFY(hits.primary.id && *hits.primary.id==2);
        auto back=hits.choose(1);
        QVERIFY(back.matched && back.occluded>75);
        QCOMPARE(back.json()["occluded"].toInt(),back.occluded);
        QVERIFY(QLineF(back.offset,QPointF(240,0)).length()<=2);
        const auto strip=scene.hits({455,180},frame);
        QVERIFY(strip.primary.matched && strip.primary.id==1);
        const auto old=scene.hits({164,180},frame);
        QVERIFY(!old.primary.id);
        QVERIFY(old.choose(1).boundsOnly);
        QCOMPARE(scene.hits({164,180}).primary.id,scene::ObjectId(1));
        front.rect=QRectF(-100,-80,200,160);
        frame=paint(scene,pose,scene.size);
        const auto full=scene.hits({404,180},frame);
        QCOMPARE(full.primary.id,scene::ObjectId(2));
        for (const auto &item : full.candidates) QVERIFY(item.id!=1 || !item.matched);
    }

    void projected()
    {
        auto scene=sample(false);
        const auto view=QTransform(1.5,0,0,1.5,-160,-90);
        auto projected=scene;
        projected.view=view;
        projected.update();
        auto samplePoint=view.map(QPointF(208,180));
        const auto saved=scene.hits(samplePoint,{},&projected);
        QVERIFY(saved.primary.projected && saved.primary.id==1);
        QCOMPARE(saved.primary.correction.map(scene.at(1).anchor()),view.map(scene.at(1).anchor()));
        const auto pose=QTransform::fromTranslate(404,180)*view;
        const auto frame=paint(scene,pose,scene.size);
        const auto hits=scene.hits({446,180},frame,&projected);
        QVERIFY(hits.primary.matched && hits.primary.id==1);
        QVERIFY(QLineF(hits.primary.offset,QPointF(282,0)).length()<=2);
        for (const auto &p : QPolygonF(scene.at(1).rect))
            QVERIFY(QLineF((scene.at(1).imageMatrix()*hits.primary.correction).map(p),pose.map(p)).length()<3);
    }

    void screenPointer()
    {
        for (int width : {120,1920}) {
            auto scene=sample(false);
            auto &layer=scene.layers.first();
            layer.object.insert("colorBlendMode",7);
            layer.pose.opacity=.82;
            scene.background=qRgb(36,72,95);
            scene.update();
            QImage atlas(width,88,QImage::Format_RGBA8888);
            atlas.fill(Qt::black);
            QPainter ink(&atlas);
            ink.fillRect(width/2,0,width/2,88,QColor(255,240,20));
            ink.end();
            scene.cacheImage(1,atlas);
            QCOMPARE(layer.mask.isEmpty(),width==120);
            const QPoint dark(134,180),light(194,180);
            const auto holes=scene.hits(dark);
            QVERIFY(!holes.primary.id && holes.candidates.size()==1);
            QVERIFY(holes.choose(1).boundsOnly);
            QCOMPARE(scene.hits(light).primary.id,scene::ObjectId{1});
            QImage drag(scene.size,QImage::Format_ARGB32_Premultiplied);
            drag.fill(Qt::transparent);
            QPainter painter(&drag);
            QVERIFY(composite::drag(painter,scene,drag.rect()));
            painter.end();
            QCOMPARE(drag.pixel(dark),scene.background);
            QVERIFY(qRed(drag.pixel(light))>200);
            // The same source under Normal must still capture black pixels.
            layer.object.insert("colorBlendMode",0);
            scene.cacheImage(1,atlas);
            QVERIFY(layer.hit(dark));
        }
    }

    void noEvidence()
    {
        auto scene=sample();
        auto &target=scene.layers.first();
        QImage blank(640,360,QImage::Format_RGB32);
        blank.fill(Qt::black);
        QVERIFY(!scene.hits({404,180},blank).primary.id);
        QImage plain=target.proxy;
        plain.fill(QColor(200,150,80));
        auto frame=paint(scene,QTransform::fromTranslate(404,180),scene.size);
        int budget=1;
        QVERIFY(!matchPose(target,{404,180},frame,QTransform{},budget));
        QCOMPARE(budget,0);
        target.proxy=plain;
        QVERIFY(!scene.hits({404,180},frame).primary.id);
        target.proxy=texture();
        target.pose.sx=0;
        scene.update();
        QVERIFY(!scene.hits({404,180},frame).primary.id);
    }
};
QTEST_GUILESS_MAIN(LivePickTest)
#include "tst_livepick.moc"
