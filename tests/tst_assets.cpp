// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/assets.h"

#include <QJsonDocument>
#include <QtTest>

using namespace wpe;

namespace {
QByteArray json(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray read(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw pkg::Error(file.errorString());
    return file.readAll();
}

QString package(const QTemporaryDir &dir, const QJsonObject &layer)
{
    const QList<QPair<QByteArray, QByteArray>> entries{
        {"scene.json", json({{"objects", QJsonArray{layer}}})},
        {"particles/test.json", R"({"material":"materials/dust.json","children":[{"name":"particles/test.json"}]})"},
        {"materials/dust.json", R"({"passes":[{"shader":"dust","textures":["dot"]}]})"},
        {"materials/dot.tex", "package"},
        {"materials/mask.tex", "mask"},
        {"effects/audio_bars/effect.json", R"({"passes":[{"material":"materials/bars.json"}]})"}
    };
    QByteArray raw;
    QDataStream stream(&raw, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << QByteArray("PKGV0024") << int(entries.size());
    quint32 offset = 0;
    for (const auto &[name, bytes] : entries) {
        stream << name << offset << quint32(bytes.size());
        offset += bytes.size();
    }
    for (const auto &entry : entries) raw += entry.second;
    const auto result = dir.filePath("source.pkg");
    pkg::writeNewFile(result, raw);
    return result;
}

QJsonObject object()
{
    const QJsonObject pass{{"textures", QJsonArray{QJsonValue::Null, "mask"}}};
    const QJsonObject fx{{"file", "effects/audio_bars/effect.json"}, {"passes", QJsonArray{pass}}};
    const QJsonObject origin{{"value", "2 4 0"}, {"script", "input.cursorWorldPosition"}};
    return {{"id", 17}, {"particle", "particles/test.json"}, {"effects", QJsonArray{fx}}, {"origin", origin}};
}
} // namespace

class AssetTest : public QObject {
    Q_OBJECT
private slots:
    void packageAndExplicitLibrary()
    {
        QTemporaryDir dir;
        const auto src = package(dir, object());
        scene::Document doc(src);
        const auto lib = dir.filePath("library");
        QVERIFY(QDir().mkpath(lib + "/shaders"));
        QVERIFY(QDir().mkpath(lib + "/materials"));
        pkg::writeNewFile(lib + "/shaders/dust.vert", "vertex");
        pkg::writeNewFile(lib + "/shaders/dust.frag", "fragment");
        pkg::writeNewFile(lib + "/materials/dot.tex", "external");
        pkg::writeNewFile(lib + "/materials/bars.json", R"({"passes":[{"textures":["dot"]}]})");

        scene::AssetCatalog onlyPackage(doc);
        auto report = onlyPackage.list();
        const auto counts = report.value("counts").toObject();
        QVERIFY(!report.value("libraryEnabled").toBool());
        for (const auto kind : {"mouse", "cursorPosition", "audio", "audioBars", "scripts", "effect", "particle"})
            QCOMPARE(counts.value(kind).toInt(), 1);
        QCOMPARE(counts.value("missing").toInt(), 3);
        QCOMPARE(counts.value("engine").toInt(), 0);
        QCOMPARE(report.value("layers").toArray().first().toObject().value("scriptPointers").toArray(),
                 QJsonArray{"/origin/script"});
        QVERIFY_THROWS_EXCEPTION(pkg::Error, onlyPackage.list(32));

        scene::AssetCatalog catalog(doc, lib);
        const auto full = catalog.list(17);
        QCOMPARE(full.value("counts").toObject().value("engine").toInt(), 3);
        QCOMPARE(full.value("counts").toObject().value("missing").toInt(), 0);
        const auto output = dir.filePath("sample");
        const auto result = catalog.extract(17, output);
        QCOMPARE(result.value("files").toInt(), 8);
        QCOMPARE(read(output + "/files/materials/dot.tex"), QByteArray("package"));
        QCOMPARE(read(output + "/files/shaders/dust.vert"), QByteArray("vertex"));
        QCOMPARE(read(output + "/files/materials/mask.tex"), QByteArray("mask"));
        const auto manifest = QJsonDocument::fromJson(read(output + "/asset.json")).object();
        QCOMPARE(manifest.value("object").toObject(), object());
        QCOMPARE(manifest.value("links"), full.value("links"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, catalog.extract(17, output));
        QCOMPARE(read(output + "/files/materials/dot.tex"), QByteArray("package"));
        QVERIFY(!doc.dirty());
    }

    void unsafeReferences()
    {
        QTemporaryDir dir;
        const auto source = package(dir, {{"id", 17}, {"particle", "particles/../../escape.json"}});
        scene::Document doc(source);
        scene::AssetCatalog assets(doc, dir.path());
        QCOMPARE(assets.list(17).value("counts").toObject().value("blocked").toInt(), 1);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, assets.extract(17, dir.filePath("target")));
        QVERIFY(!QFileInfo::exists(dir.filePath("target")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, scene::AssetCatalog(doc, dir.filePath("not-there")));
        QVERIFY(!doc.dirty());
    }

    void cursorScriptScopesAndCompiledTexture()
    {
        QTemporaryDir dir;
        auto layer = object();
        layer.remove("origin");
        layer.insert("visible", QJsonObject{{"value", true}, {"script", "return !!input.cursorWorldPosition"}});
        scene::Document doc(package(dir, layer));
        const auto install = dir.filePath("wallpaper_engine");
        const auto lib = install + "/assets";
        QVERIFY(QDir().mkpath(lib + "/materials"));
        pkg::writeNewFile(lib + "/materials/bars.json", R"({"dependencies":["materials/dot.png","materials/dot.tex-json"]})");
        const auto report = scene::AssetCatalog(doc, install).list();
        QCOMPARE(report, scene::AssetCatalog(doc, lib).list());
        QCOMPARE(report.value("counts").toObject().value("cursorOrigin").toInt(), 0);
        QCOMPARE(report.value("layers").toArray().first().toObject().value("cursorPointers").toArray(),
                 QJsonArray{"/visible/script"});
        int sources = 0;
        for (const auto &link : report.value("links").toArray()) {
            if (link.toObject().value("kind") != "dependency") continue;
            QCOMPARE(link.toObject().value("source").toString(), QString("missing"));
            QCOMPARE(link.toObject().value("compiledTexture").toString(), QString("materials/dot.tex"));
            ++sources;
        }
        QCOMPARE(sources, 2);
    }

    void liveBindingsAndRuntimeReferences()
    {
        QTemporaryDir dir;
        auto layer = object();
        layer.insert("font", "systemfont_arial");
        auto effects = layer.value("effects").toArray();
        auto fx = effects.first().toObject();
        const QJsonObject pass{{"textures", QJsonArray{"_rt_imageLayerComposite_7_a"}}};
        fx.insert("passes", QJsonArray{pass});
        effects[0] = fx;
        layer.insert("effects", effects);
        scene::Document doc(package(dir, layer));
        const auto library = dir.filePath("library");
        QVERIFY(QDir().mkpath(library + "/materials"));
        pkg::writeNewFile(library + "/materials/_rt_imageLayerComposite_7_a.tex", "ignored");
        pkg::writeNewFile(library + "/materials/bars.json", "invalid JSON");
        doc.set(17, "/origin", "1 2 3");
        const auto before = doc.status();
        const auto output = dir.filePath("export");
        const auto result = scene::AssetCatalog(doc, library).extract(17, output);
        const auto counts = result.value("counts").toObject();
        QCOMPARE(counts.value("runtime").toInt(), 2);
        QCOMPARE(counts.value("engine").toInt(), 1);
        QCOMPARE(result.value("issues").toArray().size(), 1);
        QVERIFY(!QFileInfo::exists(output + "/files/materials/_rt_imageLayerComposite_7_a.tex"));
        const auto manifest = QJsonDocument::fromJson(read(output + "/asset.json")).object();
        QCOMPARE(manifest.value("object"), doc.get(17, ""));
        QCOMPARE(doc.status(), before);
        doc.undo();
        QCOMPARE(doc.get(17, "").toObject(), layer);
    }
};
QTEST_GUILESS_MAIN(AssetTest)
#include "tst_assets.moc"
