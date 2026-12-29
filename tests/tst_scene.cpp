// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/document.h"

#include <QAbstractItemModelTester>
#include <QJsonDocument>
#include <QtTest>

using namespace wpe;
using scene::Document;

#include "scene_sample.h"

class SceneTest : public QObject {
    Q_OBJECT
private slots:
    void references()
    {
        Sample sample(R"({"objects":[{"id":1,"image":"model.json"},{"id":2,"image":"models/util/solidlayer.json"}]})");
        put(sample.tmp.filePath("files/model.json"), R"({"material":"pass.json","puppet":"missing.mdl"})");
        put(sample.tmp.filePath("files/pass.json"),
            R"({"passes":[{"shader":"genericimage2","textures":["a"]}],"dependencies":["model.json"]})");
        QVERIFY(QDir(sample.tmp.path()).mkpath("files/materials"));
        put(sample.tmp.filePath("files/materials/a.tex"), "binary");
        put(sample.tmp.filePath("wpe-package.json"),
            R"({"format":"wpe-pkg-1","version":"PKGV0021","entries":["scene.json","model.json","pass.json","materials/a.tex"]})");
        Document doc(sample.tmp.path());
        const auto graph = doc.resources(1);
        QVERIFY(graph["issues"].toArray().isEmpty());
        QCOMPARE(graph["edges"].toArray().size(), 7);
        QCOMPARE(graph["counts"].toObject()["local"].toInt(), 4);
        QCOMPARE(graph["counts"].toObject()["external"].toInt(), 2);
        QCOMPARE(graph["counts"].toObject()["unresolved"].toInt(), 1);
        QCOMPARE(doc.resources()["edges"].toArray().size(), 8);
        doc.set(1, "/image", "../outside.json");
        QCOMPARE(doc.resources(1)["edges"].toArray().size(), 1);
        doc.undo();
        QCOMPARE(doc.resources(1), graph);
    }

    void tree()
    {
        Sample sample;
        Document doc(sample.pkg);
        QAbstractItemModelTester tester(&doc, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QCOMPARE(doc.rowCount(), 1);
        auto root = doc.index(0, 0);
        QCOMPARE(root.data().toString(), "root");
        QCOMPARE(doc.rowCount(root), 2);
        const auto first = doc.index(0, 0, root);
        QCOMPARE(first.parent(), root);
        QCOMPARE(first.data(Document::IdRole).toLongLong(), 9);
        QCOMPARE(first.data(Document::OrderRole).toInt(), 0);
        QCOMPARE(doc.tree().value("roots").toArray(), QJsonArray{4});
        QCOMPARE(doc.get(9, "/unknown/a~1b~0").toInt(), 5);
        QCOMPARE(doc.get({}, "/objects/1/id").toInt(), 4);
        QSignalSpy changed(&doc, &Document::dataChanged);
        doc.set(9, "/name", "new");
        QCOMPARE(first.data().toString(), "new");
        QCOMPARE(changed.size(), 1);
    }

    void bindingsAndHistory()
    {
        Sample sample;
        Document doc(sample.pkg);
        const auto initial = doc.get(9, "/visible").toObject();
        QCOMPARE(doc.bindings(9).size(), 2);
        QCOMPARE(doc.bindings(9).at(0).toObject()["resolution"].toString(), "missing");
        QCOMPARE(doc.bindings(9).at(1).toObject()["resolution"].toString(), "resolved");
        doc.set(9, "/visible", false);
        auto expected = initial;
        expected["value"] = false;
        QCOMPARE(doc.get(9, "/visible").toObject(), expected);
        doc.set(9, "/visible", false);
        QCOMPARE(doc.status()["undoCount"].toInt(), 1);
        doc.bind(9, "/visible", QJsonValue::Null);
        expected.remove("user");
        QCOMPARE(doc.get(9, "/visible").toObject(), expected);
        doc.undo();
        doc.undo();
        QVERIFY(!doc.dirty());
        const auto restored = sample.tmp.filePath("restored.pkg");
        doc.save(restored);
        QCOMPARE(pkg::Archive(restored).readEntry("scene.json", 10000), Scene);
        doc.redo();
        doc.redo();
        QCOMPARE(doc.get(9, "/visible").toObject(), expected);
        doc.bind(9, "/visible", "flag");
        doc.set(9, "/effects/0/visible", false);
        QCOMPARE(doc.get(9, "/effects/0/visible/user").toString(), "absent");
        doc.set(4, "/text", "a longer \"string\"\n☀");
        doc.set({}, "/general/zoom", 2.5);
        doc.set(9, "/origin", "10 20 0");
        const auto path = sample.tmp.filePath("after.pkg");
        doc.save(path);
        QVERIFY(!doc.dirty());
        Document reopened(path);
        QCOMPARE(reopened.get({}, ""), doc.get({}, ""));
        QCOMPARE(pkg::Archive(path).readEntry("keep.bin", 5), QByteArray("\0X", 2));
        doc.undo();
        QVERIFY(doc.dirty());
        doc.redo();
        QVERIFY(!doc.dirty());
        doc.undo();
        doc.set(9, "/origin", "4 5 6");
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.redo());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.save(path));
        QVERIFY(doc.dirty());
    }

    void scalarBindingAndWorkspace()
    {
        Sample sample;
        Document doc(sample.tmp.path());
        const QJsonObject binding{{"name", "flag"}, {"condition", "p"}};
        doc.bind(12, "/alpha", binding);
        QCOMPARE(doc.get(12, "/alpha/user").toObject(), binding);
        doc.bind(12, "/alpha", QJsonValue::Null);
        QCOMPARE(doc.get(12, "/alpha").toDouble(), 0.8);
        doc.undo();
        doc.undo();
        QVERIFY(!doc.dirty());
    }

    void atomicLayerProperties()
    {
        const QByteArray raw = QByteArray("\xef\xbb\xbf") + "{\n  \"objects\":[\n    {\"id\":3, \"unknown\":1.5000000000000000,\n     \"text\":{\"script\":\"keep \\\"}[]\", \"value\" : \"x\", \"scriptproperties\":{\"id\":50}},\n     \"visible\":{\"user\":{\"name\":\"flag\",\"condition\":\"v\"}, \"value\":true},\n     \"origin\":{\"value\":\"1 2 3\",\"animation\":{\"f\":2}}\n    },{\"id\":4,\"text\":\"untouched\"}]\n}";
        Sample sample(raw);
        Document doc(sample.pkg);
        const auto before = doc.get(3, "");
        QSignalSpy changes(&doc, &Document::dataChanged);
        const QJsonObject fields{{"text", "第一行\n\"second\""}, {"origin", "-10 0.25 3"},
                                 {"scale", "-1 2 1"}, {"angles", "0 0 1.57"},
                                 {"alpha", 0.35}, {"visible", false}};
        doc.setLayerProperties(3, fields);
        QVERIFY(doc.dirty());
        QCOMPARE(changes.size(), 1);
        QCOMPARE(doc.status()["undoCount"].toInt(), 1);
        auto after = doc.get(3, "");
        QCOMPARE(doc.get(3, "/text/value"), fields["text"]);
        QCOMPARE(doc.get(3, "/origin/value"), fields["origin"]);
        QCOMPARE(doc.get(3, "/visible/value"), fields["visible"]);
        QCOMPARE(doc.get(3, "/origin/animation/f").toInt(), 2);
        QCOMPARE(doc.get(3, "/visible/user/condition").toString(), "v");
        QCOMPARE(doc.get(3, "/text/scriptproperties/id").toInt(), 50);
        for (const auto &key : {"scale", "angles", "alpha"})
            QCOMPARE(doc.get(3, "/" + QString(key)), fields.value(key));
        doc.setLayerProperties(3, fields);
        QCOMPARE(changes.size(), 1);
        doc.undo();
        QVERIFY(!doc.dirty());
        QCOMPARE(doc.get(3, ""), before);
        const auto restored = sample.tmp.filePath("undo.pkg");
        doc.save(restored);
        QCOMPARE(pkg::Archive(restored).readEntry("scene.json", 10000), raw);
        doc.redo();
        QCOMPARE(doc.get(3, ""), after);
        QCOMPARE(changes.size(), 3);
        const auto saved = sample.tmp.filePath("edited.pkg");
        doc.save(saved);
        const auto bytes = pkg::Archive(saved).readEntry("scene.json", 10000);
        QVERIFY(bytes.contains("\"unknown\":1.5000000000000000"));
        QVERIFY(bytes.contains("\"script\":\"keep \\\"}[]\", \"value\" : "));
        QVERIFY(bytes.contains("{\"id\":4,\"text\":\"untouched\"}"));
        Document reopened(saved);
        QCOMPARE(reopened.get(3, ""), after);
        doc.undo();
        QVERIFY(doc.dirty());
        doc.redo();
        QVERIFY(!doc.dirty());
    }

    void invalidLayerEditPreservesRedo()
    {
        Sample sample;
        Document doc(sample.pkg);
        doc.setLayerProperties(9, {{"alpha", 0.2}});
        doc.undo();
        const auto before = doc.get({}, "");
        const auto status = doc.status();
        QSignalSpy changes(&doc, &Document::dataChanged);
        const QList<QJsonObject> invalid{
            {}, {{"id", 1}}, {{"origin", "0 0"}}, {{"scale", "nan 1 2"}},
            {{"angles", true}}, {{"alpha", -1}}, {{"alpha", 1.001}},
            {{"origin", "9 8 7"}, {"alpha", 0.3}, {"text", "not a text layer"}},
            {{"origin", "3 4 5"}, {"visible", "false"}}, {{"visible", QJsonObject{{"value", false}}}},
            {{"script", "reject"}}, {{"parent", 3}}
        };
        for (const auto &fields : invalid) {
            QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.setLayerProperties(9, fields));
            QCOMPARE(doc.get({}, ""), before);
            QCOMPARE(doc.status(), status);
        }
        QCOMPARE(changes.size(), 0);
        doc.redo();
        QCOMPARE(doc.get(9, "/alpha").toDouble(), 0.2);
    }

    void rejectedEdits()
    {
        Sample sample(Scene, false);
        Document doc(sample.pkg);
        QCOMPARE(doc.status()["hasProject"].toBool(), false);
        QCOMPARE(doc.bindings(9)[0].toObject()["resolution"].toString(), "noProject");
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.undo());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/id", 7));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/parent", 9));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set({}, "/objects/0/name", "n"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/origin", "nan 1 2"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/origin", "1 2"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/missing", true));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/visible", "true"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.set(9, "/visible/script", "x"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.bind(9, "/visible", "no"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, doc.get(99, "/origin"));
        QVERIFY(!doc.dirty());
        QCOMPARE(doc.status()["undoCount"].toInt(), 0);
    }

    void invalidHierarchy_data()
    {
        QTest::addColumn<QByteArray>("raw");
        QTest::newRow("missing") << QByteArray("{}");
        QTest::newRow("duplicate") << QByteArray(R"({"objects":[{"id":1},{"id":1}]})");
        QTest::newRow("fraction") << QByteArray(R"({"objects":[{"id":1.2}]})");
        QTest::newRow("orphan") << QByteArray(R"({"objects":[{"id":1,"parent":3}]})");
        QTest::newRow("cycle") << QByteArray(R"({"objects":[{"id":7,"parent":5},{"id":5,"parent":7}]})");
    }

    void invalidHierarchy()
    {
        QFETCH(QByteArray, raw);
        Sample sample(raw);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, Document{sample.pkg});
    }
};

QTEST_GUILESS_MAIN(SceneTest)
#include "tst_scene.moc"
