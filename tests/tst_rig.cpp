// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigfixture.h"
#include "scene/rigformat.h"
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
