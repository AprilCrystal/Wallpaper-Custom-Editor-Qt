// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "assets.h"
#include "effects.h"
#include "rig.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace wpe::scene {
namespace {
using pkg::Error;
constexpr qint64 MaxJson = 16 * 1024 * 1024;
constexpr qint64 MaxTotalJson = 128 * 1024 * 1024;
constexpr qint64 MaxExport = 4LL * 1024 * 1024 * 1024;
constexpr int MaxLinks = 100000;

bool validPath(const QString &path)
{
    static const QRegularExpression unsafe(R"rx([<>:"\\|?*\x00-\x1f]|[. ]\z)rx");
    static const QRegularExpression reserved(
        R"(\A(?:con|prn|aux|nul|clock\$|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(\.|\z))",
        QRegularExpression::CaseInsensitiveOption);
    if (path.isEmpty() || path.toUtf8().size() > 4096) return false;
    const auto parts = path.split('/');
    if (parts.size() > 64) return false;
    for (const auto &part : parts)
        if (part.isEmpty() || part.size() > 255 || unsafe.match(part).hasMatch()
            || reserved.match(part).hasMatch())
            return false;
    return true;
}

bool linked(const QFileInfo &info)
{
#ifdef Q_OS_WIN
    const auto path = QDir::toNativeSeparators(info.absoluteFilePath());
    const auto attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    return info.isSymLink() || info.isJunction();
}

void checkDirectory(QString path)
{
    for (;;) {
        const QFileInfo info(path);
        if (linked(info) || !info.isDir()) throw Error("Invalid or linked directory: " + path);
        if (info.isRoot()) return;
        const auto parent = info.absolutePath();
        if (path == parent) throw Error("Invalid parent directory");
        path = parent;
    }
}

// Return an empty path for a missing resource. No arbitrary host-relative
// lookup: only paths from the known asset namespaces and inert data formats.
QString external(const QString &root, const QString &path)
{
    static const QSet<QString> folders{"materials", "models", "fonts", "particles", "effects",
                                       "sounds", "shaders", "scripts"};
    static const QSet<QString> suffixes{"json", "tex", "frag", "vert", "inc", "ttf", "otf", "mdl", "puppet"};
    if (root.isEmpty() || !folders.contains(path.section('/', 0, 0))
        || !suffixes.contains(path.section('.', -1).toLower()))
        return {};
    if (!validPath(path)) throw Error("Unsafe asset path");
    auto local = root;
    for (const auto &part : path.split('/')) {
        local = QDir(local).filePath(part);
        const QFileInfo component(local);
        if (linked(component)) throw Error("Linked asset path");
        if (!component.exists()) return {};
    }
    pkg::checkInputFile(local);
    const auto resolved = QFileInfo(local).canonicalFilePath();
    if (resolved.isEmpty() || QDir(root).relativeFilePath(resolved) != path)
        throw Error("Asset path differs from canonical name");
    return local;
}

QString fileValue(QJsonValue v)
{
    return v.isObject() ? v.toObject().value("value").toString() : v.toString();
}

void increment(QJsonObject &counts, const QString &key, int amount = 1)
{
    counts.insert(key, counts.value(key).toInt() + amount);
}

struct Features {
    QJsonArray pointers, cursorPointers;
    bool mouse = false, cursorPosition = false, audio = false, bars = false;
    void visit(QJsonValue value, const QString &pointer, int depth = 0)
    {
        if (depth > 128) throw Error("Layer data too deeply nested");
        if (value.isArray()) {
            int i = 0;
            for (const auto &v : value.toArray()) visit(v, pointer + "/" + QString::number(i++), depth + 1);
        } else if (value.isObject()) {
            const auto object = value.toObject();
            for (auto it = object.begin(); it != object.end(); ++it) {
                const auto next = pointer + "/" + json::escape(it.key());
                if (it.key() == "script" && it.value().isString()) {
                    const auto script = it.value().toString();
                    static const QRegularExpression cursor(
                        R"(\b(?:cursor(?:Move|Enter|Leave|Click|Down|Up)|input\.cursor\w*)\b)");
                    mouse |= cursor.match(script).hasMatch();
                    if (script.contains("input.cursorWorldPosition")) {
                        cursorPosition = true;
                        cursorPointers.append(next);
                    }
                    audio |= script.contains("registerAudioBuffers") || script.contains("AUDIO_RESOLUTION_");
                    pointers.append(next);
                } else {
                    if (it.key() == "audioamount" || it.key() == "audiobounds") audio = true;
                    visit(it.value(), next, depth + 1);
                }
            }
        }
    }
};

class Resolver {
public:
    Resolver(pkg::Archive &archive, const QString &root) : archive(archive), root(root)
    {
        for (const auto &e : archive.entries()) sizes.insert(e.path, e.size);
        for (const auto key : {"package", "engine", "runtime", "missing", "blocked", "scripts", "mouse",
                               "cursorPosition", "cursorOrigin", "audio", "audioBars", "effect", "particle"})
            counts.insert(key, 0);
    }

    void layer(const QJsonObject &obj)
    {
        owner = obj.value("id").toInteger();
        Features features;
        features.visit(obj, "");
        const auto effects = obj.value("effects").toArray();
        for (const auto kind : {"image", "model", "font", "particle", "path"})
            add(kind, fileValue(obj.value(kind)));
        for (const auto &value : obj.value("sound").toArray())
            add("sound", fileValue(value));
        for (const auto &effect : effects) {
            const auto fx = effect.toObject();
            const auto path = fileValue(fx.value("file"));
            add("effect", path);
            const auto lower = path.toLower();
            static const QRegularExpression bars(R"(audio[-_ ]*bars?)");
            features.bars |= bars.match(lower).hasMatch();
            // Workshop templates may have an anonymous path and localized keys.
            // Inspect the declaration only. Preserve the original keys verbatim.
            for (const auto &pass : fx.value("passes").toArray()) {
                const auto constants=pass.toObject().value("constantshadervalues").toObject();
                bool count=false, spacing=false;
                for (auto it=constants.begin();it!=constants.end();++it) {
                    const auto key=it.key().trimmed().toLower();
                    count |= key=="bar count" || key=="栏的条数";
                    spacing |= key=="bar spacing" || key=="栏的间距";
                }
                features.bars |= count && spacing;
            }
            features.audio |= features.bars || lower.contains("audio");
            features.mouse |= lower.contains("cursor") || lower.contains("mouse");
            passes(fx);
        }
        QJsonArray kinds;
        const auto mark = [&](const char *kind, bool active) {
            if (!active) return;
            kinds.append(kind);
            increment(counts, kind);
        };
        mark("particle", !fileValue(obj.value("particle")).isEmpty());
        mark("effect", !effects.isEmpty());
        mark("mouse", features.mouse);
        mark("cursorPosition", features.cursorPosition);
        mark("cursorOrigin", features.cursorPointers.contains("/origin/script"));
        mark("audio", features.audio);
        mark("audioBars", features.bars);
        if (!features.pointers.isEmpty()) kinds.append("script");
        increment(counts, "scripts", features.pointers.size());
        layers.append(QJsonObject{{"id", *owner}, {"kinds", kinds},
                                  {"effects", effects.size()}, {"scripts", features.pointers.size()},
                                  {"scriptPointers", features.pointers}, {"cursorPointers", features.cursorPointers}});
    }

    QJsonObject resolve()
    {
        owner.reset();
        for (qsizetype i = 0; i < queue.size(); ++i) {
            from = queue.at(i);
            QJsonObject resource;
            try {
                const auto raw = readJson(from);
                resource = from.startsWith("effects/") && from.endsWith("/effect.json")
                    ? effectDefinition(raw,from) : json::object(raw, from);
            } catch (const Error &e) {
                issues.append(QJsonObject{{"path", from}, {"message", QString::fromUtf8(e.what())}});
                continue;
            }
            add("material", fileValue(resource.value("material")));
            add("puppet", fileValue(resource.value("puppet")));
            for (const auto &child : resource.value("children").toArray())
                add("childParticle", fileValue(child.toObject().value("name")));
            passes(resource);
            for (const auto &dep : resource.value("dependencies").toArray())
                add("dependency", fileValue(dep));
        }
        return {{"layers", layers}, {"links", links}, {"counts", counts},
                {"issues", issues}, {"libraryEnabled", !root.isEmpty()},
                {"resolutionCounts", resolutions}, {"parseErrors",issues.size()}};
    }

private:
    void passes(const QJsonObject &obj)
    {
        for (const auto &pass : obj.value("passes").toArray()) {
            const auto p = pass.toObject();
            add("passMaterial", fileValue(p.value("material")));
            const auto shader = fileValue(p.value("shader"));
            if (!shader.isEmpty()) {
                add("vertexShader", "shaders/" + shader + ".vert");
                add("fragmentShader", "shaders/" + shader + ".frag");
            }
            for (const auto &texture : p.value("textures").toArray()) {
                const auto name = fileValue(texture);
                if (!name.isEmpty()) add("texture", "materials/" + name + ".tex");
            }
        }
    }

    void add(const QString &kind, const QString &path)
    {
        if (path.isEmpty()) return;
        if (links.size() >= MaxLinks) throw Error("Too many asset references");
        auto origin = sources.value(path);
        if (origin.isEmpty()) {
            if (!validPath(path)) origin = "blocked";
            else if (sizes.contains(path)) origin = "package";
            // Render targets and system font aliases have no loose file to look up.
            else if (path.startsWith("materials/_rt_") || path.startsWith("systemfont_")) origin = "runtime";
            else {
                try {
                    origin = external(root, path).isEmpty() ? "missing" : "engine";
                } catch (const Error &) {
                    origin = "blocked";
                }
            }
            sources.insert(path, origin);
            if ((origin == "package" || origin == "engine") && path.endsWith(".json", Qt::CaseInsensitive))
                queue.append(path);
        }
        QJsonObject link{{"from", from}, {"path", path}, {"kind", kind}, {"source", origin}};
        // A compiled texture doesn't replace a missing editor source. Show the
        // related file separately without fabricating dependencies or bytes.
        if (origin == "missing" && kind == "dependency" &&
            (path.endsWith(".png") || path.endsWith(".tex-json"))) {
            const auto compiled = path.left(path.lastIndexOf('.')) + ".tex";
            if (sizes.contains(compiled)) link.insert("compiledTexture", compiled);
        }
        auto resolution=origin;
        if (origin=="missing") {
            if (link.contains("compiledTexture")) resolution="compiled";
            else resolution=root.isEmpty() ? "library-unchecked" : "unresolved";
        }
        link.insert("resolution",resolution);
        increment(resolutions,resolution);
        if (owner) link.insert("id", *owner);
        links.append(link);
        increment(counts, origin);
    }

    QByteArray readJson(const QString &path)
    {
        const auto limit = qMin(MaxJson, MaxTotalJson - jsonBytes);
        QByteArray raw;
        if (sizes.contains(path)) {
            raw = archive.readEntry(path, limit);
        } else {
            QFile file(external(root, path));
            if (!file.open(QIODevice::ReadOnly) || file.size() > limit)
                throw Error("External asset JSON missing or too large");
            raw = file.read(limit + 1);
            if (raw.size() != file.size() || raw.size() > limit) throw Error("Invalid asset JSON read");
        }
        jsonBytes += raw.size();
        return raw;
    }

    pkg::Archive &archive;
    QString root, from = "scene.json";
    ObjectId owner;
    QHash<QString, qint64> sizes;
    QHash<QString, QString> sources;
    QJsonArray layers, links, issues;
    QJsonObject counts, resolutions;
    QStringList queue;
    qint64 jsonBytes = 0;
};
} // namespace

QString AssetCatalog::libraryDirectory(const QString &library)
{
    if (library.isEmpty()) return {};
    if (library.contains(QChar::Null) || QDir::fromNativeSeparators(library).startsWith("//"))
        throw Error("Expected a local asset directory");
    auto folder = QDir::cleanPath(QFileInfo(library).absoluteFilePath());
    checkDirectory(folder);
    if (QFileInfo(folder).fileName().compare("wallpaper_engine", Qt::CaseInsensitive) == 0) {
        folder = QDir(folder).filePath("assets");
        checkDirectory(folder);
    }
    const auto root = QFileInfo(folder).canonicalFilePath();
    if (root.isEmpty() || QDir(root).isRoot()) throw Error("Choose a specific asset directory");
    return root;
}

AssetCatalog::AssetCatalog(Document &document, const QString &library)
    : doc(document), root(libraryDirectory(library)) {}

QByteArray AssetCatalog::supplement(const QString &path, qint64 limit) const
{
    if (!validPath(path) || !(path.endsWith(".json",Qt::CaseInsensitive) ||
                              path.endsWith(".tex",Qt::CaseInsensitive) ||
                              (path.startsWith("models/") && path.endsWith(".mdl",Qt::CaseInsensitive)) ||
                              (path.startsWith("shaders/") && (path.endsWith(".frag",Qt::CaseInsensitive) ||
                                                               path.endsWith(".vert",Qt::CaseInsensitive)))))
        throw Error("Invalid preview resource path: " + path);
    const auto file=external(root,path);
    if (file.isEmpty()) throw Error("Missing resource: " + path);
    QFile input(file);
    pkg::openAssetInput(input);
    if (input.size()<=0 || input.size()>limit) throw Error("Invalid asset size: " + path);
    auto bytes=input.read(limit);
    if (bytes.size()!=input.size()) throw Error("Short asset read: " + path);
    return bytes;
}

QByteArray AssetCatalog::fontData(const QString &path, QString &origin)
{
    constexpr qint64 limit=32*1024*1024;
    if (!path.startsWith("fonts/") || !validPath(path) ||
        !(path.endsWith(".ttf",Qt::CaseInsensitive) || path.endsWith(".otf",Qt::CaseInsensitive)))
        return {};
    for (const auto &entry : doc.assets().entries()) {
        if (entry.path!=path) continue;
        origin="package";
        return doc.assets().readEntry(path,limit);
    }
    const auto file=external(root,path);
    if (file.isEmpty()) return {};
    QFile input(file);
    pkg::openAssetInput(input);
    if (input.size()<=0 || input.size()>limit) throw Error("Invalid font size");
    const auto bytes=input.read(limit);
    if (bytes.size()!=input.size()) throw Error("Short font read");
    origin="engine";
    return bytes;
}

QJsonObject AssetCatalog::list(ObjectId id)
{
    Resolver resolver(doc.assets(), root);
    if (id) resolver.layer(doc.get(id, "").toObject());
    else {
        const auto objects = doc.get({}, "").toObject().value("objects").toArray();
        for (const auto &v : objects) resolver.layer(v.toObject());
    }
    return resolver.resolve();
}

QJsonArray AssetCatalog::gaps(const QJsonObject &report) const
{
    // Walk the reverse graph only for unresolved files. A dependency in a
    // shared material can affect more than the row that was inspected.
    QHash<QString,QSet<qint64>> direct;
    QHash<QString,QSet<QString>> via;
    QMap<QString,QString> missing;
    QSet<QString> occupied;
    for (const auto &entry : doc.assets().entries())
        occupied.insert(entry.path.normalized(QString::NormalizationForm_C).toCaseFolded());
    for (const auto &v : report.value("links").toArray()) {
        const auto link=v.toObject();
        const auto path=link.value("path").toString();
        if (link.contains("id")) direct[path].insert(link.value("id").toInteger());
        else via[path].insert(link.value("from").toString());
        const auto state=link.value("resolution").toString();
        if (state=="unresolved" || state=="library-unchecked") missing.insert(path,state);
    }
    int budget=500000;
    QJsonArray gaps;
    for (auto it=missing.cbegin();it!=missing.cend();++it) {
        const auto &path=it.key();
        QString format;
        if (path.startsWith("materials/") && path.endsWith(".tex",Qt::CaseInsensitive)) format="texture";
        if (path.startsWith("fonts/") && (path.endsWith(".ttf",Qt::CaseInsensitive) ||
                                          path.endsWith(".otf",Qt::CaseInsensitive))) format="font";
        if (path.endsWith(".json",Qt::CaseInsensitive) &&
            QStringList{"models","materials","effects","particles","scripts"}.contains(path.section('/',0,0))) format="json";
        QSet<QString> seen{path};
        QStringList queue{path};
        QSet<qint64> owners;
        for (int i=0;i<queue.size() && budget>0;++i) {
            const auto key=queue.at(i);
            const auto sources=direct.value(key);
            const auto refs=via.value(key);
            budget-=int(1+sources.size()+refs.size());
            if (budget<0) break;
            owners.unite(sources);
            for (const auto &parent : refs)
                if (!seen.contains(parent)) {seen.insert(parent); queue.append(parent);}
        }
        auto ids=owners.values();
        std::sort(ids.begin(),ids.end());
        QJsonArray layers,locks;
        for (const auto id : ids) {
            layers.append(id);
            if (doc.locked(id)) locks.append(id);
        }
        QString reason;
        if (root.isEmpty() || it.value()!="unresolved") reason="library-unchecked";
        else if (budget<=0 || ids.isEmpty()) reason="unverified";
        else if (occupied.contains(path.normalized(QString::NormalizationForm_C).toCaseFolded())) reason="conflict";
        else if (format.isEmpty()) reason="unsupported";
        else if (!locks.isEmpty()) reason="locked";
        gaps.append(QJsonObject{{"path",path},{"resolution",it.value()},{"layers",layers},{"locked",locks},
                                 {"format",format},{"restorable",reason.isEmpty()},{"reason",reason}});
    }
    return gaps;
}

QJsonObject AssetCatalog::particleCheck(ObjectId id)
{
    return dependencyCheck(id,Dependency::Particle);
}

QJsonObject AssetCatalog::rigCheck(ObjectId id)
{
    return dependencyCheck(id,Dependency::Rig);
}

QJsonObject AssetCatalog::dependencyCheck(ObjectId id,Dependency kind)
{
    const bool puppet=kind==Dependency::Rig;
    // Check exactly the package index the player will receive. A loose project
    // may also contain unrelated files that are NOT in wpe-package.json.
    QHash<QString,qint64> entries;
    for (const auto &item : doc.assets().entries()) entries.insert(item.path,item.size);
    QSet<QString> active,verified,textures;
    qint64 owner=-1,bytes=0;
    int instances=0,systems=0,materials=0,visits=0;
    QString problem,reason;
    auto status=[&](bool ok) {
        QJsonObject result{{"ready",ok},{"instances",instances},{"systems",systems},
                           {"materials",materials},{"textures",textures.size()}};
        if (puppet) result.insert("models",result.take("systems"));
        if (!ok) {
            result.insert("id",owner);
            result.insert("path",problem);
            result.insert("reason",reason);
        }
        return result;
    };
    auto check=[&](bool ok,const QString &message) {
        if (!ok) throw Error(puppet ? QString(message).replace("粒子","骨骼") : message);
    };
    auto texture=[&](const QJsonValue &ref) {
        if (ref.isNull()) return;
        const auto name=fileValue(ref);
        if (name.isEmpty() && ref.isString()) return;
        const auto key="materials/"+name+".tex";
        problem=key;
        check(!name.isEmpty() && validPath(key),"粒子纹理路径无效");
        if (name.startsWith("_rt_") || textures.contains(key)) return;
        if (entries.contains(key)) check(entries.value(key)>(puppet ? 24 : 0),"粒子纹理为空或已截断");
        else {
            const auto local=external(root,key);
            check(!local.isEmpty() && QFileInfo(local).size()>0,root.isEmpty() ?
                  "包内未收录，请核对清单或选择资产库" : "找不到粒子纹理");
        }
        textures.insert(key);
    };
    const auto visit=[&](auto &&self,const QString &key,bool material)->void {
        problem=key;
        check(++visits<=MaxLinks && active.size()<24,"粒子依赖超出检查上限");
        check(validPath(key) && key.startsWith(material ? "materials/" : "particles/") &&
              key.endsWith(".json",Qt::CaseInsensitive),"粒子或材质路径无效");
        check(!active.contains(key),"粒子依赖循环");
        if (verified.contains(key)) return;
        active.insert(key);
        QByteArray data;
        if (entries.contains(key)) data=doc.assets().readEntry(key,MaxJson);
        else {
            check(!external(root,key).isEmpty(),root.isEmpty() ?
                  "包内未收录，请核对清单或选择资产库" : "粒子或材质缺失，请检查资源和展开清单");
            data=supplement(key,MaxJson);
        }
        bytes+=data.size();
        check(bytes<=MaxTotalJson,"粒子依赖超出检查上限");
        const auto object=json::object(data,key);
        if (material) {
            ++materials;
            const auto passes=object.value("passes").toArray();
            check(!passes.isEmpty(),"粒子材质缺少渲染通道");
            for (const auto &p : passes) {
                problem=key;
                check(p.isObject(),"粒子材质通道无效");
                const auto pass=p.toObject();
                if (pass.contains("material")) self(self,fileValue(pass.value("material")),true);
                for (const auto &t : pass.value("textures").toArray()) texture(t);
            }
        } else {
            ++systems;
            const auto ref=fileValue(object.value("material"));
            check(!ref.isEmpty(),"粒子系统缺少材质引用");
            self(self,ref,true);
            problem=key;
            const auto children=object.value("children");
            check(children.isUndefined() || children.isNull() || children.isArray(),"粒子子系统格式无效");
            for (const auto &v : children.toArray()) {
                const auto name=fileValue(v.toObject().value("name"));
                problem=key;
                check(!name.isEmpty(),"子系统缺少粒子引用");
                self(self,name,false);
            }
        }
        active.remove(key);
        verified.insert(key);
    };
    const auto layers=id ? QJsonArray{doc.get(id,"")} : doc.get({},"").toObject().value("objects").toArray();
    try {
        for (const auto &v : layers) {
            const auto layer=v.toObject();
            if (puppet) {
                // Only validate the model format WPE writes. Newer third-party
                // formats outside this namespace stay playable by the engine.
                const auto image=fileValue(layer.value("image"));
                if (!image.startsWith("models/wpe_rigs/",Qt::CaseInsensitive)) continue;
                owner=layer.value("id").toInteger(-1);
                problem=image;
                ++instances;
                const auto draft=rig::Draft::open(doc,owner,root);
                check(!draft.external,"包内未收录骨骼模型");
                if (!verified.contains(image)) {
                    ++systems;
                    verified.insert(image);
                }
                visit(visit,draft.model.material,true);
                continue;
            }
            const auto asset=layer.value("particle");
            if (asset.isUndefined() || asset.isNull()) continue;
            ++instances;
            owner=layer.value("id").toInteger(-1);
            visit(visit,fileValue(asset),false);
        }
    } catch (const Error &e) {
        reason=QString::fromUtf8(e.what());
        return status(false);
    }
    return status(true);
}

void AssetCatalog::requireNativeParticles()
{
    const auto result=particleCheck();
    if (!result.value("ready").toBool())
        throw Error(QString("图层 %1    %2    %3").arg(result.value("id").toInteger())
                    .arg(result.value("reason").toString(),result.value("path").toString()));
}

void AssetCatalog::requireNativeRigs()
{
    const auto result=rigCheck();
    if (!result.value("ready").toBool())
        throw Error(QString("图层 %1    %2    %3").arg(result.value("id").toInteger())
                    .arg(result.value("reason").toString(),result.value("path").toString()));
}

QJsonObject AssetCatalog::check(ObjectId id)
{
    auto report=list(id);
    QJsonArray targets;
    if (!id) targets=gaps(report);
    else {
        QSet<QString> names;
        for (const auto &v : report.value("links").toArray()) {
            const auto link=v.toObject();
            const auto state=link.value("resolution").toString();
            if (state=="unresolved" || state=="library-unchecked") names.insert(link.value("path").toString());
        }
        if (!names.isEmpty())
            for (const auto &v : gaps(list())) if (names.contains(v.toObject().value("path").toString())) targets.append(v);
    }
    report.insert("missingAssets",targets);
    report.insert("particleCheck",particleCheck(id));
    report.insert("rigCheck",rigCheck(id));
    return report;
}

QJsonObject AssetCatalog::extract(qint64 id, const QString &newDirectory)
{
    const QFileInfo dest(newDirectory);
    if (!validPath(dest.fileName()) || linked(dest) || dest.exists())
        throw Error("Expected a new asset directory");
    checkDirectory(dest.absolutePath());
    auto manifest = list(id);
    const auto counts = manifest.value("counts").toObject();
    if (counts.value("blocked").toInt()) throw Error("Unsafe or linked asset reference");
    QTemporaryDir staging(dest.absolutePath() + "/.wpe-assets-XXXXXX");
    if (!staging.isValid()) throw Error("Cannot stage asset directory");
    const QDir folder(staging.filePath("files"));
    if (!QDir().mkpath(folder.absolutePath())) throw Error("Cannot stage asset files");
    QHash<QString, QString> exported;
    qint64 bytes = 0;
    for (const auto &v : manifest.value("links").toArray()) {
        const auto link = v.toObject();
        const auto source = link.value("source").toString();
        if (source != "package" && source != "engine") continue;
        const auto path = link.value("path").toString();
        const auto key = path.normalized(QString::NormalizationForm_C).toCaseFolded();
        if (exported.contains(key)) {
            if (exported.value(key) != path) throw Error("Conflicting asset paths");
            continue;
        }
        exported.insert(key, path);
        const auto output = folder.filePath(path);
        const auto parent = QFileInfo(output).absolutePath();
        if (!QDir().mkpath(parent)) throw Error("Cannot create asset directory");
        checkDirectory(parent);
        if (source == "package") {
            doc.assets().extract(path, output);
        } else {
            QFile in(external(root, path)), out(output);
            if (!in.open(QIODevice::ReadOnly) || in.size() > MaxExport - bytes ||
                !out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
                throw Error("Cannot copy external asset");
            const auto expected = in.size();
            for (qint64 left = expected; left > 0;) {
                const auto chunk = in.read(qMin<qint64>(1024 * 1024, left));
                if (chunk.isEmpty() || out.write(chunk) != chunk.size()) throw Error("Short external asset transfer");
                left -= chunk.size();
            }
            if (!out.flush() || out.size() != expected) throw Error("Failed to write external asset");
        }
        bytes += QFileInfo(output).size();
        if (bytes > MaxExport) throw Error("Asset export exceeds 4 GiB");
    }
    manifest.insert("format", "wpe-asset-1");
    manifest.insert("object", doc.get(id, ""));
    pkg::writeNewFile(staging.filePath("asset.json"), QJsonDocument(manifest).toJson());
    if (!QDir().rename(staging.path(), dest.absoluteFilePath())) throw Error("Cannot publish assets");
    staging.setAutoRemove(false);
    return {{"id", id}, {"files", exported.size()}, {"bytes", bytes}, {"counts", counts},
            {"issues", manifest.value("issues")}};
}
} // namespace wpe::scene
