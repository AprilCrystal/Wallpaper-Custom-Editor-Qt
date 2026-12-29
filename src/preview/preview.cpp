// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "preview.h"
#include <QBuffer>
#include <QPainter>
#include <QVector3D>
#include <cmath>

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
    QJsonObject item{{"id", id}, {"code", code}};
    if (!detail.isEmpty()) item.insert("detail", detail);
    issues.append(item);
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

struct Transform {
    QTransform world;
    bool visible = true;
    double opacity = 1;
};

Transform apply(Transform parent, const QJsonObject &obj, QJsonArray &issues)
{
    const auto pos = vector(obj.value("origin"));
    const auto angle = vector(obj.value("angles"));
    const auto scale = vector(obj.value("scale"), {1, 1, 1});
    if (angle.x() || angle.y()) issue(issues, obj.value("id").toInteger(), "3d-rotation");
    parent.world.translate(pos.x(), pos.y());
    parent.world.rotateRadians(angle.z());
    parent.world.scale(scale.x(), scale.y());
    parent.visible &= value(obj.value("visible")).toBool(true);
    parent.opacity *= qBound(0., value(obj.value("alpha")).toDouble(1), 1.);
    return parent;
}

QRectF bounds(const QJsonObject &obj, QSize native)
{
    const auto size = vector(obj.value("size"), {float(native.width()), float(native.height()), 0});
    const auto alignment = value(obj.value("alignment")).toString();
    const double x = alignment.contains("left") ? 0 : alignment.contains("right") ? -size.x() : -size.x() / 2;
    const double y = alignment.contains("top") ? 0 : alignment.contains("bottom") ? -size.y() : -size.y() / 2;
    return {x, y, size.x(), size.y()};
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

Preview Renderer::texture(const QString &entry, int edge, int frame, int timeMs)
{
    auto info = textures.info(entry);
    auto pixels = textures.image(entry, frame, timeMs);
    auto meta = info.json();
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
    if (path.isEmpty()) throw pkg::Error("Layer has no base image");
    if (!obj.value("effects").toArray().isEmpty()) issue(issues, id, "effects");
    auto resource = [this](const QString &name) {
        return scene::json::object(doc.assets().readEntry(name, 16 * 1024 * 1024), name);
    };
    const bool builtin = path == "models/util/solidlayer.json";
    if (!builtin && path.startsWith("models/util/"))
        throw pkg::Error("Engine-only layer: " + path);
    const auto model = builtin ? QJsonObject{} : resource(path);
    if (builtin || model.value("solidlayer").toBool()) {
        if (frame || timeMs) throw pkg::Error("Solid layer has no frames");
        if (model.contains("instanced")) issue(issues, id, "instanced");
        const auto size = bounds(obj, {1, 1}).size().toSize();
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
    return fit(std::move(p), edge);
}

Preview Renderer::scene(int edge, const std::function<void(int)> &progress, const LayerObserver &onLayer)
{
    const auto root = doc.get({}, "").toObject();
    const auto general = root.value("general").toObject();
    const auto projection = general.value("orthogonalprojection").toObject();
    const QSize canvas(projection.value("width").toInt(1920), projection.value("height").toInt(1080));
    const auto size = outputSize(canvas, edge);
    QImage output(size, QImage::Format_ARGB32_Premultiplied);
    if (output.isNull()) throw pkg::Error("Cannot allocate scene");
    QJsonArray issues;
    if (projection.isEmpty()) issue(issues, -1, "default-projection");
    output.fill(value(general.value("clearenabled")).toBool()
                    ? color(general.value("clearcolor"), {}) : QColor(Qt::transparent));
    QPainter painter(&output);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    // Coordinates are bottom-left in the scene, top-left in decoded images.
    Transform base;
    base.world.translate(0, size.height());
    base.world.scale(double(size.width()) / canvas.width(), -double(size.height()) / canvas.height());
    QHash<qint64, Transform> states;
    const auto objects = root.value("objects").toArray();
    QHash<qint64, QJsonObject> lookup;
    for (const auto &v : objects) lookup.insert(v.toObject().value("id").toInteger(), v.toObject());
    int drawn = 0, hidden = 0, solids = 0, failed = 0;
    qsizetype done = 0;
    for (const auto &v : objects) {
        if (progress) progress(int(100 * done++ / objects.size()));
        const auto obj = v.toObject();
        const auto id = obj.value("id").toInteger();
        try {
            // Document already validated the parent graph. Resolve it iteratively
            // without relying on parents preceding children in draw order.
            QList<qint64> chain;
            auto ancestor = id;
            while (ancestor >= 0 && !states.contains(ancestor)) {
                chain.append(ancestor);
                ancestor = lookup.value(ancestor).value("parent").toInteger(-1);
            }
            auto state = states.value(ancestor, base);
            while (!chain.isEmpty()) {
                const auto current = chain.takeLast();
                state = apply(state, lookup.value(current), issues);
                states.insert(current, state);
            }
            if (!state.visible || !state.opacity) {
                ++hidden;
                continue;
            }
            if (!value(obj.value("image")).isString()) {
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
            if (!solid) tint(p.pixels, color(obj.value("color")));
            const auto target = bounds(obj, p.pixels.size());
            painter.setWorldTransform(state.world);
            painter.scale(1, -1);
            painter.setOpacity(state.opacity);
            painter.drawImage(target, p.pixels);
            ++drawn;
            solids += solid;
        } catch (const pkg::Error &e) {
            const auto detail = QString::fromUtf8(e.what());
            const bool special = detail.startsWith("Engine-only layer:");
            issue(issues, id, special ? "engine-layer" : "resource-error", detail);
            if (!special) ++failed;
        }
    }
    painter.end();
    return {std::move(output).convertToFormat(QImage::Format_RGBA8888),
            {{"width", canvas.width()}, {"height", canvas.height()}, {"drawn", drawn},
             {"textures", drawn - solids}, {"hidden", hidden}, {"failed", failed}, {"issues", issues},
             {"mode", "static-defaults"}}};
}
} // namespace wpe
