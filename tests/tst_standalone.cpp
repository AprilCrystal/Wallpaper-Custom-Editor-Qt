// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "project/movie.h"
#include "moviefixture.h"
#include <QtTest>

using namespace wpe;
using namespace wpe::project;

namespace {
double xPosition(const QImage &frame)
{
    double sum=0;
    int pixels=0;
    for (int y=40;y<80;++y) {
        for (int x=0;x<frame.width();++x) {
            const auto pixel=frame.pixel(x,y);
            if (qGreen(pixel)>215 && qRed(pixel)>230) {
                sum+=x+.5;
                ++pixels;
            }
        }
    }
    return pixels<550 ? -1 : sum/pixels;
}
QByteArray read(const QString &name)
{
    QFile f(name);
    if (!f.open(QIODevice::ReadOnly)) throw pkg::Error("Test file missing");
    return f.readAll();
}
} // namespace

class StandaloneTest : public QObject {
    Q_OBJECT
private slots:
    void clip()
    {
        QTemporaryDir tmp;
        const auto path=tmp.filePath("潮汐 02.mp4");
        QVERIFY(moviefixture::write(path,2));
        const auto m=Movie::read(path);
        QCOMPARE(m->durationMs,4000);
        QCOMPARE(m->samples,100);
        QCOMPARE(m->input.size,QSize(320,180));
        QCOMPARE(m->audioTracks,2);
        QCOMPARE(m->videoTracks,1);
        QCOMPARE(m->otherTracks,0);
        QCOMPARE(m->digest,QCryptographicHash::hash(read(path),QCryptographicHash::Sha256));
        QVERIFY(QFile::rename(path,tmp.filePath("original.mp4")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->frame(4000));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({0,4001}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({-1,4000}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({2000,1000}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({0,4000,2}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({0,4000,-3}));
        auto cancel=[](int){return false;};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({500,1500},cancel));
        int percent=0;
        auto slice=m->cut({1000,3000,1},[&](int p){percent=p;return true;});
        QCOMPARE(percent,100);
        QCOMPARE(slice->audioTracks,1);
        QCOMPARE(slice->samples,50);
        QCOMPARE(slice->durationMs,2000);
        QVERIFY(qAbs(xPosition(slice->frame(0))-98)<1.0);
        QVERIFY(qAbs(xPosition(slice->frame(1000))-148)<1.0);
        int seek=-1;
        QVERIFY(qAbs(xPosition(slice->frame(1999,&seek))-196)<1.0);
        QVERIFY(seek>=1959 && seek<2000);
        const auto quiet=m->cut({0,4000,Range::Silent});
        QCOMPARE(quiet->audioTracks,0);
        QCOMPARE(quiet->samples,100);
        QCOMPARE(quiet->frame(1000),m->frame(1000));
        const auto both=m->cut({120,1120});
        QCOMPARE(both->audioTracks,2);
        QCOMPARE(both->durationMs,1000);
        QVERIFY(qAbs(xPosition(both->frame(0))-54)<1.0);
        pkg::writeNewStream(path,[&](QIODevice &out){m->write(out);});
        QCOMPARE(read(path),read(tmp.filePath("original.mp4")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,pkg::writeNewStream(path,[&](QIODevice &out){m->write(out);}));
    }
};

QTEST_GUILESS_MAIN(StandaloneTest)
#include "tst_standalone.moc"
