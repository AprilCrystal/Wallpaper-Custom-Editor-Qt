// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scene/assets.h"
#include "scene/effects.h"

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

// Synthetic declaration metadata only. No installation files or working shaders.
void syntheticTemplate(const QString &assets, const QByteArray &suffix = {}, bool unsafe = false)
{
    const auto root = QDir(assets).filePath("effects/scroll");
    QVERIFY(QDir().mkpath(root + "/materials/effects"));
    QVERIFY(QDir().mkpath(root + "/shaders/effects"));
    const QString material = "materials/effects/scroll.json";
    const QJsonArray deps{material, "shaders/effects/scroll.vert",
                          unsafe ? "../outside.frag" : "shaders/effects/scroll.frag"};
    const auto spec = json({{"name", "Example"}, {"version", 1}, {"dependencies", deps},
                            {"passes", QJsonArray{QJsonObject{{"material", material}}}}});
    pkg::writeNewFile(root + "/effect.json", spec);
    pkg::writeNewFile(root + '/' + material, R"({"passes":[{"shader":"effects/scroll"}]})");
    pkg::writeNewFile(root + "/shaders/effects/scroll.vert", R"(uniform float x; // {"material":"speedx","label":"X","default":0.2,"range":[-2,2]}
uniform float y; // {"material":"speedy","default":0.2,"range":[-2,2]})");
    pkg::writeNewFile(root + "/shaders/effects/scroll.frag", QByteArray(
        R"(uniform vec2 tiles; // {"material":"repeat","default":"1 1","range":[0.01,10]})") + suffix);
}
} // namespace

class AssetTest : public QObject {
    Q_OBJECT
private slots:
    void particleSnapshotGate()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        scene::Document doc("Check",640,360,"#000000");
        const QString file="particles/original.json";
        doc.appendLayer({{"particle",file},{"id",1}},{});
        auto check=[&]{return scene::AssetCatalog(doc,dir.path()).particleCheck();};
        auto fails=[&](const QString &what) {
            const auto state=doc.status();
            const auto result=check();
            QCOMPARE(result["id"].toInt(),1);
            QCOMPARE(result["path"].toString(),what);
            QVERIFY(!result["ready"].toBool());
            QVERIFY_EXCEPTION_THROWN(scene::AssetCatalog(doc,dir.path()).requireNativeParticles(),pkg::Error);
            QCOMPARE(doc.status(),state);
        };
        fails(file);
        doc.appendAsset(file,"{}");
        fails(file);
        doc.undo();
        doc.appendAsset(file,R"({"material":"materials/r.json","children":[{"name":"particles/b.json"}]})");
        fails("materials/r.json");
        doc.appendAsset("materials/r.json",R"({"passes":[{"textures":[null,"_rt_image","rgb"]}]})");
        fails("materials/rgb.tex");
        QVERIFY(QDir().mkpath(dir.filePath("materials")));
        pkg::writeNewFile(dir.filePath("materials/rgb.tex"),"fixture");
        fails("particles/b.json");
        doc.appendAsset("particles/b.json",R"({"material":"materials/r.json","children":[{"name":"particles/original.json"}]})");
        fails(file);
        doc.undo();
        doc.appendAsset("particles/b.json",R"({"material":"materials/r.json","children":[{"name":"particles/../bad.json"}]})");
        fails("particles/../bad.json");
        doc.undo();
        doc.appendAsset("particles/b.json",R"({"material":"materials/r.json"})");
        doc.appendLayer({{"particle",file},{"id",2}},{});
        const auto ok=check();
        QVERIFY(ok["ready"].toBool());
        QCOMPARE(ok["systems"].toInt(),2);
        QCOMPARE(ok["instances"].toInt(),2);
        QCOMPARE(ok["textures"].toInt(),1);
        scene::AssetCatalog(doc,dir.path()).requireNativeParticles();
        QVERIFY(!scene::AssetCatalog(doc).particleCheck()["ready"].toBool());
        // A broken in-project definition must not fall through to a library copy.
        QVERIFY(QDir().mkpath(dir.filePath("particles")));
        pkg::writeNewFile(dir.filePath("particles/b.json"),R"({"material":"materials/r.json"})");
        doc.undo();
        doc.undo();
        doc.appendAsset("particles/b.json","{");
        fails("particles/b.json");
    }

    void effectTemplateAndHistory()
    {
        QTemporaryDir dir;
        const auto install = dir.filePath("wallpaper_engine");
        const auto library = install + "/assets";
        syntheticTemplate(library);
        const auto items = scene::effectTemplates(install);
        QCOMPARE(items, scene::effectTemplates(library));
        QCOMPARE(items.size(), 1);
        const auto info = items.first().toObject();
        QCOMPARE(info.value("name").toString(), QString("scroll"));
        const auto fields = info.value("parameters").toArray();
        QCOMPARE(fields.size(), 3);
        const auto x = fields.first().toObject();
        QCOMPARE(x.value("name").toString(), QString("speedx"));
        QCOMPARE(x.value("value").toDouble(), 0.2);
        QCOMPARE(x.value("min").toInt(), -2);
        QCOMPARE(x.value("max").toInt(), 2);
        const QJsonObject layer{{"id", 17}, {"image", "models/util/solidlayer.json"}};
        scene::Document doc(package(dir, layer));
        const auto before = doc.assets().entries().size();
        const auto first = scene::addEffect(doc, 17, install, "scroll", {{"speedx", -0.4}, {"repeat", "2 3"}});
        QCOMPARE(first.value("index").toInt(), 0);
        QCOMPARE(first.value("addedFiles").toInt(), 4);
        QCOMPARE(doc.assets().entries().size(), before + 4);
        const auto effect = doc.get(17, "/effects/0").toObject();
        QCOMPARE(effect.value("file").toString(), QString("effects/scroll/effect.json"));
        QVERIFY(effect.value("visible").toBool());
        const auto pass = effect.value("passes").toArray().first().toObject();
        QVERIFY(effect.value("id").toInteger() > 17);
        QVERIFY(pass.value("id").toInteger() > effect.value("id").toInteger());
        const auto values = pass.value("constantshadervalues").toObject();
        QCOMPARE(values.value("speedx").toDouble(), -0.4);
        QCOMPARE(values.value("speedy").toDouble(), 0.2);
        QCOMPARE(values.value("repeat").toString(), QString("2 3"));
        const auto second = scene::addEffect(doc, 17, library, "scroll");
        QCOMPARE(second.value("index").toInt(), 1);
        QCOMPARE(second.value("addedFiles").toInt(), 0);
        QVERIFY(second.value("effectId").toInteger() > first.value("passId").toInteger());
        QCOMPARE(doc.assets().entries().size(), before + 4);
        doc.undo();
        QCOMPARE(doc.get(17, "/effects").toArray().size(), 1);
        QCOMPARE(doc.assets().entries().size(), before + 4);
        doc.undo();
        QCOMPARE(doc.get(17, "").toObject(), layer);
        QCOMPARE(doc.assets().entries().size(), before);
        QVERIFY(!doc.dirty());
        doc.redo();
        const auto target = dir.filePath("saved.pkg");
        doc.save(target);
        scene::Document reopened(target);
        QCOMPARE(reopened.get(17, "/effects/0").toObject(), effect);
        const auto root = library + "/effects/scroll/";
        QCOMPARE(reopened.assets().readEntry("effects/scroll/effect.json", 4096), read(root + "effect.json"));
        for (const auto path : {"materials/effects/scroll.json", "shaders/effects/scroll.vert",
                                "shaders/effects/scroll.frag"})
            QCOMPARE(reopened.assets().readEntry(path, 4096), read(root + path));
    }

    void effectTemplateFailures()
    {
        QTemporaryDir dir;
        const auto library = dir.filePath("library");
        const auto changed = dir.filePath("changed");
        const auto unsafe = dir.filePath("unsafe");
        syntheticTemplate(library);
        syntheticTemplate(changed, "\n// changed");
        syntheticTemplate(unsafe, {}, true);
        scene::Document doc(package(dir, {{"id", 17}, {"image", "models/util/solidlayer.json"}}));
        const auto initial = doc.status();
        QVERIFY_THROWS_EXCEPTION(pkg::Error, scene::effectTemplates({}));
        QVERIFY(scene::effectTemplates(unsafe).isEmpty());
        QVERIFY_THROWS_EXCEPTION(pkg::Error, scene::addEffect(doc, 17, unsafe, "scroll"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error, scene::addEffect(doc, 17, library, "../scroll"));
        for (const auto &bad : {QJsonObject{{"unknown", 1}}, QJsonObject{{"speedx", true}},
                                QJsonObject{{"speedx", 2.01}}, QJsonObject{{"repeat", "1"}},
                                QJsonObject{{"repeat", "0 2"}}, QJsonObject{{"repeat", "1 nan"}}})
            QVERIFY_THROWS_EXCEPTION(pkg::Error, scene::addEffect(doc, 17, library, "scroll", bad));
        QCOMPARE(doc.status(), initial);
        scene::addEffect(doc, 17, library, "scroll");
        const auto after = doc.status();
        const auto fragment = doc.assets().readEntry("shaders/effects/scroll.frag", 4096);
        QVERIFY_THROWS_EXCEPTION(pkg::Error, scene::addEffect(doc, 17, changed, "scroll"));
        QCOMPARE(doc.status(), after);
        QCOMPARE(doc.assets().readEntry("shaders/effects/scroll.frag", 4096), fragment);
    }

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
        const auto totals=report.value("resolutionCounts").toObject();
        QCOMPARE(totals.value("compiled").toInt(),2);
        QCOMPARE(totals.value("unresolved").toInt(),2);
        QCOMPARE(totals.value("library-unchecked").toInt(),0);
        const auto unconfigured=scene::AssetCatalog(doc).list().value("resolutionCounts").toObject();
        QCOMPARE(unconfigured.value("library-unchecked").toInt(),3);
        QCOMPARE(unconfigured.value("unresolved").toInt(),0);
        const auto library=scene::AssetCatalog(doc,lib);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,library.supplement("materials/../outside.json",1024));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,library.supplement("materials/bars.json",1));
        QVERIFY(library.supplement("materials/bars.json",1024).contains("dot.png"));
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
