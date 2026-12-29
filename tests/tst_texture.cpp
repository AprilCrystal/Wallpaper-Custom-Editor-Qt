// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "texture/texture.h"
#include <QtTest>

using namespace wpe;

namespace {
QByteArray tex(bool atlas = false)
{
    QByteArray raw("TEXV0005\0TEXI0001\0", 18);
    QDataStream s(&raw, QIODevice::Append);
    s.setByteOrder(QDataStream::LittleEndian);
    s.setFloatingPointPrecision(QDataStream::SinglePrecision);
    s << 0 << (atlas ? 4 : 0) << 2 << 2 << 1 << 2 << 0;
    s.writeRawData("TEXB0004\0", 9);
    s << 1 << -1 << 0 << 1 << 2 << 2 << 0 << 0 << 16;
    const auto rgba = QByteArray::fromHex("ff00008000ff00ff0000ff40ffff0000");
    s.writeRawData(rgba.data(), rgba.size());
    if (atlas) {
        s.writeRawData("TEXS0003\0", 9);
        s << 2 << 1 << 1;
        for (int i = 0; i < 2; ++i)
            s << 0 << 0.f << float(1 - i) << float(i) << 1.f << 0.f << 0.f << 1.f;
    }
    return raw;
}
QString package(const QTemporaryDir &dir, const QByteArray &data)
{
    const auto name = dir.filePath("fixture.pkg");
    QByteArray raw;
    QDataStream s(&raw, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s << QByteArray("PKGV0024") << 1 << QByteArray("a.tex") << 0 << quint32(data.size());
    pkg::writeNewFile(name, raw + data);
    return name;
}
} // namespace

class TextureTest : public QObject {
    Q_OBJECT
private slots:
    void cropAndCache()
    {
        QTemporaryDir dir;
        pkg::Archive archive(package(dir, tex()));
        texture::Store store(archive);
        QCOMPARE(store.list().size(), 1);
        QCOMPARE(store.info("a.tex").size(), QSize(1, 2));
        QCOMPARE(store.status()["misses"].toInt(), 0);
        auto image = store.image("a.tex");
        QCOMPARE(image.pixelColor(0, 0), QColor(255, 0, 0, 128));
        QCOMPARE(image.pixelColor(0, 1), QColor(0, 0, 255, 64));
        QCOMPARE(store.image("a.tex"), image);
        QCOMPARE(store.status()["hits"].toInt(), 1);
        QCOMPARE(store.status()["usedBytes"].toInt(), 8);
        store.setLimit(0);
        QCOMPARE(store.status()["evictions"].toInt(), 1);
        QCOMPARE(store.image("a.tex"), image);
        QCOMPARE(store.status()["bypassed"].toInt(), 1);
        QCOMPARE(store.status()["usedBytes"].toInt(), 0);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, store.image("a.tex", 0, 10));
        store.clear();
        QCOMPARE(store.status()["headers"].toInt(), 0);
    }
    void sprite()
    {
        QTemporaryDir dir;
        pkg::Archive archive(package(dir, tex(true)));
        texture::Store store(archive);
        QCOMPARE(store.info("a.tex").frames.size(), 2);
        QCOMPARE(store.image("a.tex").pixelColor(0, 0), QColor(0, 255, 0));
        QCOMPARE(store.image("a.tex", 1).pixelColor(0, 0), QColor(0, 0, 255, 64));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, store.image("a.tex", 2));
    }
    void badRanges()
    {
        QTemporaryDir dir;
        pkg::Archive archive(package(dir, tex().chopped(1)));
        texture::Store store(archive);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, store.info("a.tex"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive.readRange("a.tex", -1, 1));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, archive.readRange("a.tex", 1, std::numeric_limits<qint64>::max()));
    }
    void blocks()
    {
        const QRect area(1, 1, 3, 2);
        auto color = QByteArray::fromHex("000000f8ffffffff");
        QCOMPARE(texture::decodeBlocks(7, color, {4, 4}, area).pixelColor(0, 0).alpha(), 0);
        auto bc2 = QByteArray(8, char(0xaa)) + color;
        QCOMPARE(texture::decodeBlocks(6, bc2, {4, 4}, area).pixelColor(0, 0), QColor(170, 0, 0, 170));
        auto bc3 = QByteArray::fromHex("00ffffffffffffff") + color;
        QCOMPARE(texture::decodeBlocks(4, bc3, {4, 4}, area).pixelColor(0, 0), QColor(170, 0, 0));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, texture::decodeBlocks(4, color, {4, 4}, area));
    }
};
QTEST_GUILESS_MAIN(TextureTest)
#include "tst_texture.moc"
