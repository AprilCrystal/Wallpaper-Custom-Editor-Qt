// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "preview.h"
#include "projection.h"
#include "scene/components.h"
#include "scene/assets.h"
#include <QFontDatabase>
#include <QRawFont>
#include <QScopeGuard>
#include <QJsonDocument>
#include <QBuffer>
#include <QCryptographicHash>
#include <QPainter>
#include <QVector3D>
#include <cmath>
#include <algorithm>

namespace wpe {
namespace {
QJsonValue value(QJsonValue v)
{
    return v.isObject() ? v.toObject().value("value") : v;
}

QVector3D vector(QJsonValue v, QVector3D fallback = {})
{
    const auto parts = value(v).toString().simplified().split(' ');
    if (parts.size() < 2) return fallback;
    for (int i = 0; i < qMin(3, parts.size()); ++i) {
        bool ok;
        const auto n = parts[i].toFloat(&ok);
        if (!ok || !std::isfinite(n) || std::abs(n) > 1e7) throw pkg::Error("Invalid vector");
        fallback[i] = n;
    }
    return fallback;
}

QColor color(QJsonValue v, QVector3D fallback = {1, 1, 1})
{
    const auto c = vector(v, fallback);
    return QColor::fromRgbF(qBound(0.f, c.x(), 1.f), qBound(0.f, c.y(), 1.f), qBound(0.f, c.z(), 1.f));
}

QSize outputSize(QSize size, int edge)
{
    if (size.isEmpty() || size.width() > 32768 || size.height() > 32768 || edge < 0 || edge > 32768)
        throw pkg::Error("Invalid render size");
    if (edge && qMax(size.width(), size.height()) > edge) {
        size.scale(edge, edge, Qt::KeepAspectRatio);
        size = size.expandedTo(QSize(1, 1));
    }
    if (qint64(size.width()) * size.height() > 64 * 1024 * 1024)
        throw pkg::Error("Render exceeds 64 Mi pixels. Specify a smaller maxEdge.");
    return size;
}

Preview fit(Preview p, int edge)
{
    const QSize size = outputSize(p.pixels.size(), edge);
    if (size != p.pixels.size())
        p.pixels = p.pixels.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                       .convertToFormat(QImage::Format_RGBA8888);
    if (p.pixels.isNull()) throw pkg::Error("Cannot resize preview");
    return p;
}

void issue(QJsonArray &issues, qint64 id, const QString &code, const QString &detail = {})
{
    QJsonObject item{{"id", id}, {"code", code},
                     {"severity", code=="resource-error" ? "error" : "info"}};
    static const QSet<QString> approximate{"blend-fallback","3d-rotation","instanced","puppet",
                                            "default-projection","extra-passes","model","text"};
    const auto category=code=="resource-error" ? QString("resource")
        : code=="system-font" || code=="off-canvas" ? code
        : approximate.contains(code) ? QString("static-limit") : QString("native");
    item.insert("category",category);
    if (!detail.isEmpty()) item.insert("detail", detail);
    issues.append(item);
}

QJsonObject summary(const QJsonArray &issues)
{
    QMap<QString,QSet<qint64>> groups;
    int errors=0;
    for (const auto &v : issues) {
        const auto entry=v.toObject();
        if (entry.value("severity")=="error") { ++errors; continue; }
        const auto key=entry.value("category").toString();
        groups[key].insert(entry.value("id").toInteger());
    }
    QJsonObject info;
    for (auto it=groups.cbegin();it!=groups.cend();++it) {
        auto ids=it.value().values();
        std::sort(ids.begin(),ids.end());
        QJsonArray list;
        for (const auto id : ids) list.append(id);
        info.insert(it.key(),list);
    }
    return {{"errors",errors},{"info",info}};
}

void tint(QImage &pixels, QColor c)
{
    if (c == Qt::white) return;
    const int factors[] = {c.red(), c.green(), c.blue()};
    for (int y = 0; y < pixels.height(); ++y) {
        auto *p = pixels.scanLine(y);
        for (int x = 0; x < pixels.width(); ++x, p += 4)
            for (int i = 0; i < 3; ++i)
                p[i] = (p[i] * factors[i] + 127) / 255;
    }
}

Preview textLayer(const QJsonObject &object, const QString &text, const QByteArray &bytes, const QString &origin)
{
    const auto pointSize = qBound(1., plain(object.value("pointsize")).toDouble(32), 768.);
    int handle=-1;
    const auto cleanup=qScopeGuard([&] { if (handle>=0) QFontDatabase::removeApplicationFont(handle); });
    QFont font;
    QString source="system";
    const auto key=plain(object.value("font")).toString().toLower();
    if (key.startsWith("systemfont_")) {
        auto family=key.mid(11).remove(' ');
        if (family=="comicsans") family="comicsansms";
        const auto families=QFontDatabase::families();
        for (const auto &installed : families) {
            if (installed.toLower().remove(' ')==family) {
                font.setFamily(installed);
                source="installed";
                break;
            }
        }
    } else if (!bytes.isEmpty()) {
        handle=QFontDatabase::addApplicationFontFromData(bytes);
        const auto names=handle<0 ? QStringList{} : QFontDatabase::applicationFontFamilies(handle);
        if (!names.isEmpty()) {
            font.setFamilies(names);
            const QRawFont face(bytes,16);
            if (face.isValid()) font.setStyleName(face.styleName());
            source=origin;
        }
    }
    font.setPixelSize(qRound(pointSize * 96. / 72.));
    const QFontMetrics metrics(font);
    auto size = layerBounds(object, metrics.size(Qt::TextExpandTabs, text)).size().toSize();
    size = outputSize(size.expandedTo({1, 1}), 0);
    QImage image(size, QImage::Format_RGBA8888);
    if (image.isNull()) throw pkg::Error("Cannot allocate text layer");
    image.fill(plain(object.value("opaquebackground")).toBool()
                 ? color(object.value("backgroundcolor"), {}) : QColor(Qt::transparent));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(color(object.value("color")));
    const auto h = plain(object.value("horizontalalign")).toString();
    const auto v = plain(object.value("verticalalign")).toString();
    const auto align = (h == "left" ? Qt::AlignLeft : h == "right" ? Qt::AlignRight : Qt::AlignHCenter)
                     | (v == "top" ? Qt::AlignTop : v == "bottom" ? Qt::AlignBottom : Qt::AlignVCenter);
    painter.drawText(image.rect(), int(align) | Qt::TextExpandTabs, text);
    painter.end();
    return {image, {{"codec","text"},{"fontSource",source},{"fontFamily",font.family()},{"width",size.width()},{"height",size.height()}}};
}
} // namespace

QByteArray Preview::png() const
{
    QByteArray data;
    QBuffer out(&data);
    if (!out.open(QIODevice::WriteOnly) || !pixels.save(&out, "PNG"))
        throw pkg::Error("PNG encoding failed");
    return data;
}

QJsonObject Renderer::exportProject(const QString &directory, const QString &format,
                                    const QString &title, bool preview)
{
    const auto cover = preview ? scene(512).png() : QByteArray{};
    return doc.exportProject(directory, format, title, cover);
}

QJsonObject Renderer::effectStack(qint64 id)
{
    auto result=scene::effectStack(doc,id);
    QJsonArray sources;
    auto append=[&](int effect,int pass,int slot,const QJsonValue &input) {
        const auto name=value(input).toString();
        if (name.isEmpty()) return;
        const auto entry="materials/"+name+".tex";
        QJsonObject item{{"effect",effect},{"pass",pass},{"slot",slot},{"entry",entry}};
        try {
            const auto info=textures.info(entry);
            item.insert("codec",info.codec);
            item.insert("width",info.size().width());
            item.insert("height",info.size().height());
        } catch (const pkg::Error &) {
            // May be an engine resource or a render target. Never resolve outside the archive.
        }
        sources.append(item);
    };
    const auto layer=doc.get(id,"").toObject();
    const auto image=value(layer.value("image")).toString();
    if (!image.isEmpty() && !image.startsWith("models/util/")) {
        auto read=[this](const QString &file) {
            return QJsonDocument::fromJson(doc.assets().readEntry(file,16*1024*1024)).object();
        };
        try {
            const auto material=read(image).value("material").toString();
            const auto first=read(material).value("passes").toArray().at(0).toObject();
            append(-1,0,0,first.value("textures").toArray().at(0));
        } catch (const pkg::Error &) {}
    }
    const auto effects=layer.value("effects").toArray();
    for (int i=0;i<effects.size();++i) {
        const auto passes=effects.at(i).toObject().value("passes").toArray();
        for (int p=0;p<passes.size();++p) {
            const auto maps=passes.at(p).toObject().value("textures").toArray();
            for (int slot=0;slot<maps.size() && slot<16;++slot)
                append(i,p,slot,maps.at(slot));
        }
    }
    result.insert("sources",sources);
    return result;
}

bool Renderer::inPackage(const QString &name) const
{
    for (const auto &entry : doc.assets().entries())
        if (entry.path==name) return true;
    return false;
}

QJsonObject Renderer::resource(const QString &name)
{
    constexpr int limit=16*1024*1024;
    const auto data=assetRoot.isEmpty() || inPackage(name)
        ? doc.assets().readEntry(name,limit)
        : scene::AssetCatalog(doc,assetRoot).supplement(name,limit);
    return scene::json::object(data,name);
}

Preview Renderer::texture(const QString &entry, int edge, int frame, int timeMs)
{
    // Reuse the validated TEX parser for loose files. Do not mix successive
    // libraries into the package's decoded cache or override a corrupt member.
    std::unique_ptr<pkg::Archive> local;
    std::unique_ptr<texture::Store> loose;
    if (!assetRoot.isEmpty() && !inPackage(entry)) {
        const auto bytes=scene::AssetCatalog(doc,assetRoot).supplement(entry,256*1024*1024);
        local=std::make_unique<pkg::Archive>("PKGV0024","{}");
        local->prepareAppend({{entry,bytes}},2).apply(true);
        loose=std::make_unique<texture::Store>(*local);
    }
    auto &store=loose ? *loose : textures;
    auto info = store.info(entry);
    auto pixels = store.image(entry, frame, timeMs);
    auto meta = info.json();
    if (loose) meta.insert("source","engine");
    meta.insert("frame", frame);
    meta.insert("timeMs", timeMs);
    if (!info.frames.isEmpty()) {
        const auto &f = info.frames[frame];
        meta.insert("page", f.page);
        meta.insert("x", f.rect.x());
        meta.insert("y", f.rect.y());
        meta.insert("duration", f.duration);
    }
    return fit({pixels, meta}, edge);
}

Preview Renderer::source(const QJsonObject &obj, int frame, int timeMs, QJsonArray &issues)
{
    const auto id = obj.value("id").toInteger();
    const auto path = value(obj.value("image")).toString();
    if (path.isEmpty() && plain(obj.value("text")).isString()) {
        if (frame || timeMs) throw pkg::Error("Text layer has no frames");
        const auto fontPath=plain(obj.value("font")).toString();
        QString origin;
        QByteArray bytes;
        if (fontPath.startsWith("fonts/")) {
            try {
                // Do not let an unavailable external library prevent use of a local font.
                bytes=scene::AssetCatalog(doc).fontData(fontPath,origin);
                if (origin.isEmpty() && !assetRoot.isEmpty())
                    bytes=scene::AssetCatalog(doc,assetRoot).fontData(fontPath,origin);
            } catch (const pkg::Error &) {}
        }
        // Cache raster pixels only. No installed font or registration survives
        // the operation. Changing a loose file or style invalidates the key.
        QJsonObject style;
        for (const auto key : {"text","font","pointsize","size","alignment","color","backgroundcolor",
                               "opaquebackground","horizontalalign","verticalalign"})
            style.insert(key,plain(obj.value(key)));
        style.insert("_origin",origin);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(QJsonDocument(style).toJson(QJsonDocument::Compact));
        hash.addData(bytes);
        const auto key=hash.result();
        Preview result;
        if (const auto *cached=textImages.object(key)) result=*cached;
        else {
            result=textLayer(obj,plain(obj.value("text")).toString(),bytes,origin);
            textImages.insert(key,new Preview(result),result.pixels.sizeInBytes()+1024);
        }
        if (!fontPath.isEmpty() && result.meta.value("fontSource")=="system") issue(issues,id,"system-font",fontPath);
        if (!obj.value("effects").toArray().isEmpty()) issue(issues, id, "effects");
        return result;
    }
    if (path.isEmpty()) throw pkg::Error("Layer has no base image");
    if (!obj.value("effects").toArray().isEmpty()) issue(issues, id, "effects");
    const bool builtin = path == "models/util/solidlayer.json" && !inPackage(path);
    if (!builtin && path.startsWith("models/util/") && !inPackage(path))
        throw pkg::Error("Engine-only layer: " + path);
    const auto model = builtin ? QJsonObject{} : resource(path);
    if (model.value("composelayer").toBool()) throw pkg::Error("Engine-only layer: " + path);
    if (builtin || model.value("solidlayer").toBool()) {
        if (frame || timeMs) throw pkg::Error("Solid layer has no frames");
        if (model.contains("instanced")) issue(issues, id, "instanced");
        const auto size = layerBounds(obj, {1, 1}).size().toSize();
        // During composition a one-pixel swatch suffices even for a large fill.
        QImage pixel(1, 1, QImage::Format_RGBA8888);
        pixel.fill(color(obj.value("color")));
        return {pixel, {{"codec", "solid"}, {"width", size.width()}, {"height", size.height()}}};
    }
    if (model.contains("puppet")) issue(issues, id, "puppet");
    const auto material = model.value("material").toString();
    const auto passes = resource(material).value("passes").toArray();
    const auto maps = passes.at(0).toObject().value("textures").toArray();
    const auto name = value(maps.at(0)).toString();
    if (name.isEmpty()) throw pkg::Error("Missing base texture in " + material);
    if (passes.size() > 1 || maps.size() > 1) issue(issues, id, "extra-passes");
    auto p = texture("materials/" + name + ".tex", 0, frame, timeMs);
    p.meta.insert("model", path);
    p.meta.insert("material", material);
    return p;
}

Preview Renderer::layer(qint64 id, int edge, int frame, int timeMs)
{
    QJsonArray issues;
    auto p = source(doc.get(id, "").toObject(), frame, timeMs, issues);
    if (p.meta.value("codec") == "solid") {
        const auto size = outputSize({p.meta.value("width").toInt(), p.meta.value("height").toInt()}, edge);
        p.pixels = p.pixels.scaled(size);
    }
    p.meta.insert("id", id);
    p.meta.insert("issues", issues);
    p.meta.insert("issueSummary",summary(issues));
    return fit(std::move(p), edge);
}

Preview Renderer::scene(int edge, const std::function<void(int)> &progress, const LayerObserver &onLayer, Layout *interactive,
                        bool useProjectDefaults)
{
    const auto root = doc.get({}, "").toObject();
    const auto general = root.value("general").toObject();
    const auto projection = general.value("orthogonalprojection").toObject();
    if (interactive && useProjectDefaults) throw pkg::Error("Projected coordinates are read-only");
    auto evaluated=useProjectDefaults ? projectDefaults(doc,assetRoot) : Projection{Layout::from(root),{}};
    auto &layout=evaluated.layout;
    const auto canvas = layout.size;
    const auto size = outputSize(canvas, edge);
    QImage output(size, QImage::Format_ARGB32_Premultiplied);
    if (output.isNull()) throw pkg::Error("Cannot allocate scene");
    QJsonArray issues;
    if (projection.isEmpty()) issue(issues, -1, "default-projection");
    output.fill(value(general.value("clearenabled")).toBool()
                    ? color(general.value("clearcolor"), {}) : QColor(Qt::transparent));
    QPainter painter(&output);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    layout.background = output.pixel(0, 0);
    const auto scaling = QTransform::fromScale(double(size.width()) / canvas.width(),
                                              double(size.height()) / canvas.height());
    QJsonObject fonts;
    QJsonArray videoLayers;
    int drawn = 0, hidden = 0, solids = 0, texts = 0, failed = 0;
    qsizetype done = 0;
    for (const auto &state : std::as_const(layout.layers)) {
        if (progress) progress(int(100 * done++ / layout.layers.size()));
        const auto &obj = state.object;
        const auto id = state.id;
        try {
            const auto angle = vector(obj.value("angles"));
            if (angle.x() || angle.y()) issue(issues, id, "3d-rotation");
            if (!state.visible || !state.opacity) {
                ++hidden;
                continue;
            }
            if (obj.value("origin").toObject().contains("script") && !evaluated.report.value("resolvedOrigins").toArray().contains(id))
                issue(issues,id,"script-position");
            if (!value(obj.value("image")).isString() && !plain(obj.value("text")).isString()) {
                for (const auto &key : {"text", "particle", "model", "sound", "camera", "path"})
                    if (obj.contains(key)) issue(issues, id, key);
                continue;
            }
            auto p = source(obj, 0, 0, issues);
            const bool solid = p.meta.value("codec") == "solid";
            if (solid && !obj.value("effects").toArray().isEmpty()) {
                // An effects carrier drawn as a plain opaque rectangle can hide the whole scene.
                issue(issues, id, "effect-carrier");
                continue;
            }
            if (onLayer) onLayer(id, p);
            if (p.meta.value("codec")=="MP4") videoLayers.append(id);
            const bool isText = p.meta.value("codec") == "text";
            if (isText) {
                const auto source=p.meta.value("fontSource").toString();
                fonts.insert(source,fonts.value(source).toInt()+1);
            }
            if (!solid && !isText) tint(p.pixels, color(obj.value("color")));
            const auto target = layerBounds(obj, p.pixels.size());
            if (interactive) layout.cacheImage(id, p.pixels);
            painter.setWorldTransform(state.imageMatrix() * scaling);
            if (!state.imageMatrix().mapRect(target).intersects(QRectF(QPointF(),canvas)))
                issue(issues,id,"off-canvas");
            if (plain(obj.value("colorBlendMode")).toInt() && state.composition()==QPainter::CompositionMode_SourceOver)
                issue(issues,id,"blend-fallback");
            painter.setCompositionMode(state.composition());
            painter.setOpacity(state.opacity);
            painter.drawImage(target, p.pixels);
            ++drawn;
            solids += solid;
            texts += isText;
        } catch (const pkg::Error &e) {
            const auto detail = QString::fromUtf8(e.what());
            const bool special = detail.startsWith("Engine-only layer:");
            issue(issues, id, special ? "engine-layer" : "resource-error", detail);
            if (!special) ++failed;
        }
    }
    painter.end();
    if (interactive) { layout.includeGroupBounds(); *interactive = std::move(layout); }
    return {std::move(output).convertToFormat(QImage::Format_RGBA8888),
            {{"width", canvas.width()}, {"height", canvas.height()}, {"drawn", drawn},
             {"textures", drawn - solids - texts}, {"texts", texts}, {"fontSources",fonts}, {"hidden", hidden}, {"failed", failed}, {"issues", issues},
             {"issueSummary",summary(issues)},{"mode", useProjectDefaults ? "project-defaults" : "static-defaults"},
             {"projection",evaluated.report},{"videoLayers",videoLayers}}};
}
} // namespace wpe
