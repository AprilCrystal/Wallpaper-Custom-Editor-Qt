// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "pkg/archive.h"

#include <QBuffer>
#include <QDataStream>
#include <QTemporaryDir>
#include <QtTest>

using namespace wpe::pkg;

namespace {
// Construct binary fixtures independently of the production serializer.
using Files = QList<QPair<QByteArray, QByteArray>>;
QByteArray fixture(const Files &entries)
{
    QByteArray raw;
    QDataStream stream(&raw, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << QByteArray("PKGV0024") << quint32(entries.size());
    quint32 offset = 0;
    for (const auto &[path, data] : entries) {
        stream << path << offset << quint32(data.size());
        offset += data.size();
    }
    for (const auto &entry : entries)
        raw += entry.second;
    return raw;
}

void put(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray get(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(file.errorString());
    return file.readAll();
}
} // namespace

class PackageTest : public QObject {
    Q_OBJECT
private slots:
    void indexedRead()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath("原包.pkg");
        const QByteArray payload("ab\0cd", 5);
        put(file, fixture({{"materials/云.tex", payload}, {"scene.json", "{}"}}));
        Archive archive(file);
        QCOMPARE(archive.version(), "PKGV0024");
        QCOMPARE(archive.entries().size(), 2);
        QCOMPARE(archive.entries()[1].offset, 5u);
        QCOMPARE(archive.dataStart(), QFileInfo(file).size() - 7);
        QBuffer out;
        QVERIFY(out.open(QIODevice::WriteOnly));
        archive.copyEntry("scene.json", out);
        QCOMPARE(out.data(), "{}");
        const auto dest = dir.filePath("copy.tex");
        archive.extract("materials/云.tex", dest);
        QCOMPARE(get(dest), payload);
        QVERIFY_THROWS_EXCEPTION(Error, archive.extract("scene.json", dest));
        QCOMPARE(get(dest), payload);
        QVERIFY_THROWS_EXCEPTION(Error, archive.extract("missing", dir.filePath("absent")));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Hidden | QDir::Files).size(), 2);
    }

    void invalidIndex_data()
    {
        QTest::addColumn<QByteArray>("data");
        const QByteArray valid = fixture({{"abc", "123"}, {"def", "456"}});
        QTest::newRow("bad-magic") << QByteArray(valid).replace(4, 4, "FAIL");
        QTest::newRow("bad-count") << QByteArray(valid).replace(12, 4, QByteArray(4, '\xff'));
        QTest::newRow("truncated-index") << valid.left(25);
        QTest::newRow("truncated-file") << valid.chopped(1);
        QTest::newRow("trailing-bytes") << (valid + '!');
        QTest::newRow("invalid-utf8") << QByteArray(valid).replace(20, 1, QByteArray(1, '\xff'));
        QTest::newRow("invalid-path-size") << QByteArray(valid).replace(16, 4, QByteArray(4, '\xff'));
        QTest::newRow("overlap") << QByteArray(valid).replace(38, 4, QByteArray(4, '\0'));
        QTest::newRow("gap") << QByteArray(valid).replace(23, 1, QByteArray(1, '\1'));
        QTest::newRow("overflow") << QByteArray(valid).replace(42, 4, QByteArray(4, '\xff'));
        QTest::newRow("duplicate") << fixture({{"a", "1"}, {"a", "2"}});
        QTest::newRow("case-collision") << fixture({{"A/p", "1"}, {"a/P", "2"}});
        QTest::newRow("file-vs-dir") << fixture({{"a/b", "1"}, {"a", "2"}});
        for (const QByteArray &name : QList<QByteArray>{
                 "../outside", "x/../a", "x//a", "./a", "X:/a", "/abs", "\\\\server\\file",
                 "name:ads", "a/COM1.txt", "CON", "aux .png", "a.", "a ", "a\\b", "a/*", "dir/"})
            QTest::newRow(name.constData()) << fixture({{name, "1"}});
    }

    void invalidIndex()
    {
        QFETCH(QByteArray, data);
        QTemporaryDir dir;
        const auto file = dir.filePath("invalid.pkg");
        put(file, data);
        QVERIFY_THROWS_EXCEPTION(Error, Archive{file});
    }
};

QTEST_GUILESS_MAIN(PackageTest)
#include "tst_pkg.moc"
