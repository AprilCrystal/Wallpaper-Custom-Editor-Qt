// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "pkg/archive.h"

#include <QBuffer>
#include <QDataStream>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include <filesystem>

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

    void roundTrip()
    {
        QTemporaryDir dir;
        const auto source = dir.filePath("input.pkg");
        const auto work = dir.filePath("已解包");
        const auto same = dir.filePath("same.pkg");
        const auto edited = dir.filePath("edited.pkg");
        Files entries{{"z/empty", ""}, {"scene.json", "{}"},
                      {"materials/星 空.tex", QByteArray(1024 * 1024 + 13, '\xff')},
                      {"a/more/nested/last", "tail"}};
        const auto raw = fixture(entries);
        put(source, raw);
        Archive(source).unpack(work);
        QVERIFY_THROWS_EXCEPTION(Error, Archive(source).unpack(work));
        QCOMPARE(get(work + "/files/z/empty"), QByteArray());
        QCOMPARE(get(work + "/files/materials/星 空.tex"), entries[2].second);
        put(work + "/files/editor-backup.tmp", "unlisted");
        pack(work, same);
        QCOMPARE(get(same), raw);

        entries[1].second = R"({"objects":[{"id":3}]})";
        put(work + "/files/scene.json", entries[1].second);
        pack(work, edited);
        QCOMPARE(get(edited), fixture(entries));
        const Archive reopened(edited);
        QCOMPARE(reopened.entries().size(), entries.size());
        QCOMPARE(reopened.entries()[2].offset, entries[1].second.size());
        QVERIFY_THROWS_EXCEPTION(Error, pack(work, source));
        QCOMPARE(get(source), raw);
    }

    void invalidWorkspace_data()
    {
        QTest::addColumn<QByteArray>("manifest");
        QTest::newRow("broken-json") << QByteArray("{");
        QTest::newRow("missing-format") << QByteArray("{}");
        auto entry = [](const QJsonArray &paths, const QString &version = "PKGV0024") {
            return QJsonDocument(QJsonObject{{"format", "wpe-pkg-1"}, {"version", version},
                                             {"entries", paths}}).toJson();
        };
        QTest::newRow("bad-version") << entry({"scene.json"}, "PKGV0024!");
        QTest::newRow("no-entries") << entry({});
        QTest::newRow("bad-type") << entry({5});
        QTest::newRow("workspace-escape") << entry({"../wpe-package.json"});
        QTest::newRow("workspace-duplicate") << entry({"scene.json", "SCENE.JSON"});
        QTest::newRow("missing-resource") << entry({"scene.json", "missing.tex"});
    }

    void invalidWorkspace()
    {
        QFETCH(QByteArray, manifest);
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("files"));
        put(dir.filePath("files/scene.json"), "{}");
        put(dir.filePath("wpe-package.json"), manifest);
        const auto dest = dir.filePath("out.pkg");
        QVERIFY_THROWS_EXCEPTION(Error, pack(dir.path(), dest));
        QVERIFY(!QFileInfo::exists(dest));
    }

    void cleanupFailedUnpack()
    {
        QTemporaryDir dir;
        const auto source = dir.filePath("input.pkg");
        put(source, fixture({{"ok", "ok"}, {"z/tail", QByteArray(65536, 'x')}}));
        Archive archive(source);
        QVERIFY(QFile::resize(source, 256));
        const auto work = dir.filePath("work");
        QVERIFY_THROWS_EXCEPTION(Error, archive.unpack(work));
        QVERIFY(!QFileInfo::exists(work));
        const auto folders = QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot;
        QVERIFY(QDir(dir.path()).entryList(folders).isEmpty());
    }

    void looseProject()
    {
        QTemporaryDir dir;
        const auto source = dir.filePath("source.pkg");
        const auto output = dir.filePath("project");
        const auto repacked = dir.filePath("repacked.pkg");
        Files entries{{"models/tree.json", "{}"}, {"scene.json", "old"}, {"files/name", "literal files/"}};
        put(source, fixture(entries));
        Archive(source).publishProject(output, {}, false, "{}", "edited", "preview");
        entries[1].second = "edited";
        QCOMPARE(get(output + "/files/name"), entries[2].second);
        const auto manifest = QJsonDocument::fromJson(get(output + "/wpe-package.json")).object();
        QCOMPARE(manifest.value("format").toString(), "wpe-scene-1");
        QCOMPARE(manifest.value("version").toString(), "PKGV0024");
        pack(output, repacked);
        QCOMPARE(get(repacked), fixture(entries));

        put(dir.filePath("private.bin"), "outside");
        for (auto name : {"../private.bin", "models/../../private.bin", "PROJECT.json", "preview.png",
                          "wpe-package.json", "scene.pkg", "models/../project.json", "scene.json:stream"}) {
            auto tampered = manifest;
            tampered.insert("entries", QJsonArray{"scene.json", name});
            put(output + "/wpe-package.json", QJsonDocument(tampered).toJson());
            const auto target = dir.filePath("unsafe.pkg");
            QVERIFY_THROWS_EXCEPTION(Error, pack(output, target));
            QVERIFY(!QFileInfo::exists(target));
        }
    }

    void projectConflictsAndCleanup()
    {
        QTemporaryDir dir;
        const auto src = dir.filePath("source.pkg");
        const auto dest = dir.filePath("export");
        for (auto name : {"Project.JSON", "preview.png", "WPE-PACKAGE.JSON/resource", "scene.pkg"}) {
            put(src, fixture({{"scene.json", "{}"}, {name, "conflict"}}));
            for (bool packed : {true, false})
                QVERIFY_THROWS_EXCEPTION(Error, Archive(src).publishProject(dest, {}, packed, "{}", "{}", {}));
        }
        put(src, fixture({{"scene.json", "{}"}, {"assets/tail", QByteArray(65536, 'x')}}));
        Archive archive(src);
        QVERIFY(QFile::resize(src, 256));
        for (bool packed : {true, false})
            QVERIFY_THROWS_EXCEPTION(Error, archive.publishProject(dest, {}, packed, "{}", "{}", "cover"));
        QVERIFY(QDir(dir.path()).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }

    void rejectHardLinkedResource()
    {
        QTemporaryDir dir;
        const auto project = dir.filePath("project");
        QVERIFY(QDir().mkpath(project));
        put(project + "/scene.json", "{}");
        put(project + "/project.json", "{}");
        put(project + "/wpe-package.json",
            R"({"format":"wpe-scene-1","version":"PKGV0021","entries":["scene.json","linked.bin"]})");
        const auto outside = dir.filePath("outside.bin");
        put(outside, "private");
        std::error_code error;
        std::filesystem::create_hard_link(QFileInfo(outside).filesystemFilePath(),
                                          QFileInfo(project + "/linked.bin").filesystemFilePath(), error);
        if (error) QSKIP("Temporary filesystem does not support creating hard links");
        const auto target = dir.filePath("unsafe.pkg");
        QVERIFY_THROWS_EXCEPTION(Error, pack(project, target));
        QVERIFY(!QFileInfo::exists(target));
        QCOMPARE(get(outside), "private");
    }
};

QTEST_GUILESS_MAIN(PackageTest)
#include "tst_pkg.moc"
