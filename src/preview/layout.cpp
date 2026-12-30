// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "layout.h"
#include "scene/blend.h"
#include <QtMath>
#include <cmath>

namespace wpe {
using pkg::Error;
QJsonValue plain(QJsonValue v)
{
    return v.isObject() ? v.toObject().value("value") : v;
}

namespace {
QStringList parts(const QJsonObject &obj, const QString &key)
{
    return plain(obj.value(key)).toString().simplified().split(' ', Qt::SkipEmptyParts);
}

double number(const QStringList &items, int i, double fallback = 0)
{
    if (i >= items.size()) return fallback;
    bool ok = false;
    const auto n = items.at(i).toDouble(&ok);
    if (!ok || !std::isfinite(n) || std::abs(n) > 1e7) throw Error("Invalid layer vector");
    return n;
}

Pose readPose(const QJsonObject &obj)
{
    const auto pos = parts(obj, "origin"), scale = parts(obj, "scale");
    return {{number(pos, 0), number(pos, 1)}, number(scale, 0, 1), number(scale, 1, 1),
            qRadiansToDegrees(number(parts(obj, "angles"), 2)),
            qBound(0., plain(obj.value("alpha")).toDouble(1), 1.),
            plain(obj.value("visible")).toBool(true)};
}
} // namespace

QRectF layerBounds(const QJsonObject &obj, QSize native)
{
    auto size = parts(obj, "size");
    const double w = number(size, 0, native.width()), h = number(size, 1, native.height());
    const auto align = plain(obj.value("alignment")).toString();
    const auto x = align.contains("left") ? 0. : align.contains("right") ? -w : -w / 2;
    const auto y = align.contains("top") ? 0. : align.contains("bottom") ? -h : -h / 2;
    return {x, y, w, h};
}

QTransform Pose::matrix() const
{
    QTransform local;
    local.translate(origin.x(), origin.y());
    local.rotate(rotation);
    local.scale(sx, sy);
    return local;
}

QJsonObject Pose::updated(const QJsonObject &obj, const QJsonObject &args) const
{
    QJsonObject fields;
    auto assign = [&](const QString &key, int component, double n) {
        if (!std::isfinite(n) || std::abs(n) > 1e7) throw Error("Transform outside supported range");
        auto values = fields.contains(key) ? fields.value(key).toString().split(' ') : parts(obj, key);
        if (values.isEmpty()) values = QString(key == "scale" ? "1 1 1" : "0 0 0").split(' ');
        if (values.size() != 3) throw Error("Expected three vector components");
        values[component] = QString::number(n, 'g', 16);
        fields.insert(key, values.join(' '));
    };
    if (args.contains("x")) assign("origin", 0, args.value("x").toDouble());
    if (args.contains("y")) assign("origin", 1, args.value("y").toDouble());
    if (args.contains("scaleX")) assign("scale", 0, args.value("scaleX").toDouble());
    if (args.contains("scaleY")) assign("scale", 1, args.value("scaleY").toDouble());
    if (args.contains("rotation")) assign("angles", 2, qDegreesToRadians(args.value("rotation").toDouble()));
    if (args.contains("opacity")) fields.insert("alpha", args.value("opacity"));
    if (args.contains("blendMode")) fields.insert("colorBlendMode",args.value("blendMode"));
    for (const auto &key : {"visible", "text"})
        if (args.contains(key)) fields.insert(key, args.value(key));
    return fields;
}

bool Layer::isText() const
{
    return plain(object.value("image")).toString().isEmpty() && plain(object.value("text")).isString();
}

int Layer::blendMode() const { return scene::blend::mode(object); }
bool Layer::ignoresOpacity() const { return scene::blend::ignoresOpacity(blendMode()) && !isText(); }

QPainter::CompositionMode Layer::composition() const
{
    // Native modes with different endpoints or coverage use composite::draw.
    switch (blendMode()) {
    case 1: return QPainter::CompositionMode_Darken;
    case 2: return QPainter::CompositionMode_Multiply;
    case 3: return QPainter::CompositionMode_ColorBurn;
    case 6: return QPainter::CompositionMode_Lighten;
    case 7: return QPainter::CompositionMode_Screen;
    case 8: return QPainter::CompositionMode_ColorDodge;
    case 9: case 31: return QPainter::CompositionMode_Plus;
    case 11: return QPainter::CompositionMode_Overlay;
    case 12: return QPainter::CompositionMode_SoftLight;
    case 13: return QPainter::CompositionMode_HardLight;
    case 18: return QPainter::CompositionMode_Difference;
    case 19: return QPainter::CompositionMode_Exclusion;
    default: return QPainter::CompositionMode_SourceOver;
    }
}

QTransform Layer::imageMatrix() const
{
    return QTransform::fromScale(1, -1) * world;
}

QPointF Layer::localDelta(QPointF delta) const
{
    bool ok;
    const auto inverse = parent.inverted(&ok);
    if (!ok) throw Error("Cannot drag through a zero-scale parent");
    return inverse.map(delta) - inverse.map(QPointF());
}

QJsonObject Layer::state() const
{
    const auto c = anchor();
    QJsonObject out{{"selected",true},{"id",id},{"x",pose.origin.x()},{"y",pose.origin.y()},
                    {"scaleX",pose.sx},{"scaleY",pose.sy},{"rotation",pose.rotation},
                    {"visible",pose.visible},{"opacity",pose.opacity},{"canvasX",c.x()},{"canvasY",c.y()},
                    {"effectiveVisible",drawn()}};
    out.insert("locked",locked);
    if (scene::blend::surface(object)) {
        const auto blendMode=scene::blend::mode(object);
        out.insert("blendMode",blendMode);
        out.insert("ignoresOpacity",ignoresOpacity());
        out.insert("blendEditable",!locked && scene::blend::supported(blendMode));
        out.insert("blendBound",object.value("colorBlendMode").isObject());
    }
    if (plain(object.value("text")).isString()) out.insert("text", plain(object.value("text")));
    QJsonArray corners;
    for (const auto &pt : imageMatrix().map(QPolygonF(rect)).mid(0, 4))
        corners.append(QJsonArray{pt.x(), pt.y()});
    out.insert("corners", corners);
    return out;
}

Layout Layout::from(const QJsonObject &root)
{
    const auto projection = root.value("general").toObject().value("orthogonalprojection").toObject();
    Layout result;
    result.size = {projection.value("width").toInt(1920), projection.value("height").toInt(1080)};
    const auto objects = root.value("objects").toArray();
    for (const auto &v : objects) {
        Layer l;
        l.object = v.toObject();
        l.id = l.object.value("id").toInteger();
        l.pose = readPose(l.object);
        l.rect = layerBounds(l.object, {});
        result.index.insert(l.id, int(result.layers.size()));
        result.layers.append(l);
    }
    // Document has validated IDs and cycles. Resolve parents once, independently of draw order.
    QSet<int> seen;
    for (int i = 0; i < result.layers.size(); ++i) {
        QList<int> chain;
        for (int j = i; j >= 0 && !seen.contains(j); ) {
            chain.append(j);
            seen.insert(j);
            j = result.index.value(result.layers.at(j).object.value("parent").toInteger(-1), -1);
        }
        while (!chain.isEmpty()) result.hierarchy.append(chain.takeLast());
    }
    result.update();
    return result;
}

void Layout::update()
{
    const auto root=QTransform(1, 0, 0, -1, 0, size.height()) * view;
    for (int i : std::as_const(hierarchy)) {
        auto &l = layers[i];
        const int p = index.value(l.object.value("parent").toInteger(-1), -1);
        l.parent = p < 0 ? root : layers.at(p).world;
        l.locked = l.object.value("locktransforms").toBool() || (p>=0 && layers.at(p).locked);
        const auto driven=[&](const QString &key) {
            const auto v=l.object.value(key).toObject();
            return v.value("script").isString() || v.contains("animation");
        };
        l.dynamicShape=driven("scale") || driven("angles") || (p>=0 && layers.at(p).dynamicShape);
        l.moving=l.dynamicShape || driven("origin") || (p>=0 && layers.at(p).moving);
        l.visible = l.pose.visible && (p < 0 || layers.at(p).visible);
        l.opacity = l.pose.opacity * (p < 0 ? 1 : layers.at(p).opacity);
        l.world = l.pose.matrix() * l.parent;
    }
}

const Layer &Layout::at(qint64 id) const
{
    if (!index.contains(id)) throw Error("Unknown layer ID");
    return layers.at(index.value(id));
}

// Pure black in an unprocessed Screen image leaves the background unchanged
// even when the atlas has no transparent pixels. Keep its bounds selectable.
static bool screenBlackPasses(const Layer &layer)
{
    return layer.blendMode()==7 && !layer.isText() && layer.object.value("effects").toArray().isEmpty();
}

void Layout::cacheImage(qint64 id, const QImage &image)
{
    auto &l = layers[index.value(id)];
    l.rect = layerBounds(l.object, image.size());
    // Keep interaction proxies separate from the full-resolution LRU. The
    // aggregate pixel budget is 64 MiB, plus up to 32 MiB of native hit masks.
    const int edge = qMin(1536, int(std::sqrt(16777216. / qMax(1, int(layers.size())))));
    l.proxy = image.width() > edge || image.height() > edge
        ? image.scaled(edge, edge, Qt::KeepAspectRatio, Qt::FastTransformation) : image;
    const qsizetype count = qsizetype(image.width()) * image.height();
    const auto bytes = (count + 7) / 8;
    maskBytes-=l.mask.size();
    l.mask.clear();
    if (bytes + maskBytes <= 32 * 1024 * 1024 && l.proxy.size() != image.size()) {
        l.mask = QByteArray(bytes, 0);
        maskBytes += bytes;
        auto *bits = reinterpret_cast<uchar *>(l.mask.data());
        const auto *pixels = image.constBits();
        const bool screen=screenBlackPasses(l);
        for (qsizetype i = 0; i < count; ++i) {
            const auto *p=pixels+i*4;
            if (p[3] && (!screen || p[0] || p[1] || p[2])) bits[i >> 3] |= 1 << (i & 7);
        }
    }
    l.nativeSize = image.size();
}

bool Layer::hit(QPointF point) const
{
    if (proxy.isNull() || !drawn() || rect.isEmpty()) return false;
    bool ok;
    const auto p = imageMatrix().inverted(&ok).map(point);
    if (!ok || !rect.contains(p) || p.x() >= rect.right() || p.y() >= rect.bottom()) return false;
    if (ignoresOpacity()) return true;
    const auto u = (p.x() - rect.x()) / rect.width(), v = (p.y() - rect.y()) / rect.height();
    if (!mask.isEmpty()) {
        const auto w = nativeSize.width(), h = nativeSize.height();
        const auto i = qMin(h - 1, int(v * h)) * w + qMin(w - 1, int(u * w));
        return mask.at(i >> 3) & (1 << (i & 7));
    }
    const auto pixel=proxy.pixel(qMin(proxy.width() - 1, int(u * proxy.width())),
                                 qMin(proxy.height() - 1, int(v * proxy.height())));
    return qAlpha(pixel) && (qRed(pixel) || qGreen(pixel) || qBlue(pixel) || !screenBlackPasses(*this));
}

scene::ObjectId Layout::pick(QPointF point) const
{
    if (point.x() < 0 || point.y() < 0 || point.x() >= size.width() || point.y() >= size.height()) return {};
    for (auto it = layers.crbegin(); it != layers.crend(); ++it)
        if (!it->locked && it->hit(point)) return it->id;
    return {};
}

bool Layout::refreshEffects(QJsonObject before,QJsonObject after)
{
    const auto old=before.take("objects").toArray();
    const auto next=after.take("objects").toArray();
    if (before!=after || old.size()!=layers.size() || next.size()!=layers.size()) return false;
    QList<int> updates;
    for (int i=0;i<layers.size();++i) {
        auto a=old.at(i).toObject(), b=next.at(i).toObject();
        if (layers.at(i).object!=a) return false;
        if (a==b) continue;
        if (a.take("effects").toArray().isEmpty() || b.take("effects").toArray().isEmpty() || a!=b) return false;
        updates.append(i);
    }
    if (updates.isEmpty()) return false;
    for (int i : std::as_const(updates)) layers[i].object=next.at(i).toObject();
    return true;
}

void Layout::includeGroupBounds()
{
    // Parent-local extents are only for editing. Don't put proxy geometry
    // into the document or synthesize a drawable for an empty group.
    for (auto it=hierarchy.crbegin();it!=hierarchy.crend();++it) {
        const auto &child=layers.at(*it);
        int p=index.value(child.object.value("parent").toInteger(-1),-1);
        if (p<0 || !child.visible || child.rect.isEmpty()) continue;
        auto &parent=layers[p];
        if (!parent.proxy.isNull() || parent.object.contains("image") || parent.object.contains("text")) continue;
        const auto reflect=QTransform::fromScale(1,-1);
        parent.rect=parent.rect.united((reflect*child.pose.matrix()*reflect).mapRect(child.rect));
    }
}

scene::ObjectId Layout::selectedGroup(scene::ObjectId hit, scene::ObjectId selected) const
{
    if (!selected || !hit || !index.contains(*selected)) return hit;
    const auto &group=at(*selected);
    if (group.locked || group.rect.isEmpty() || !group.proxy.isNull()) return hit;
    for (int i=index.value(*hit,-1); i>=0;) {
        auto parent=layers.at(i).object.value("parent").toInteger(-1);
        if (parent==*selected) return selected;
        i=index.value(parent,-1);
    }
    return hit;
}

QList<qint64> Layout::moveRoots(const QList<qint64> &ids) const
{
    QSet<qint64> included(ids.begin(),ids.end());
    for (auto id : ids) at(id);
    QList<qint64> roots;
    for (int i : hierarchy) {
        const auto &l = layers[i];
        if (included.contains(l.object.value("parent").toInteger(-1))) included.insert(l.id);
        else if (included.contains(l.id)) roots.append(l.id);
    }
    return roots;
}

void moveLayers(scene::Document &doc, const QList<qint64> &ids, QPointF delta)
{
    if (delta.isNull()) return;
    const auto layout = Layout::from(doc);
    QMap<qint64,QJsonObject> fields;
    for (auto id : layout.moveRoots(ids)) {
        const auto &layer = layout.at(id);
        const auto next = layer.pose.origin + layer.localDelta(delta);
        fields.insert(id,layer.pose.updated(layer.object,{{"x",next.x()},{"y",next.y()}}));
    }
    doc.setLayerGroup(fields);
}

QJsonObject editLayer(scene::Document &doc, qint64 id, const QJsonObject &args)
{
    const auto layout = Layout::from(doc);
    const auto &l = layout.at(id);
    auto changes = args;
    if (args.contains("dx")) {
        auto pos = l.pose.origin + l.localDelta({args.value("dx").toDouble(), args.value("dy").toDouble()});
        changes.insert("x", pos.x());
        changes.insert("y", pos.y());
    }
    doc.setLayerProperties(id, l.pose.updated(l.object, changes));
    return Layout::from(doc).at(id).state();
}
} // namespace wpe
