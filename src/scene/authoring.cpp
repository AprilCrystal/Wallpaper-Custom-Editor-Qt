// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "authoring.h"
#include "assets.h"
#include "rig.h"

#include <QColor>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QtEndian>
#include <lz4.h>
#include <limits>

namespace wpe::scene {
namespace {
QString triple(double x, double y, double z)
{
    return QString("%1 %2 %3").arg(x, 0, 'f', 7).arg(y, 0, 'f', 7).arg(z, 0, 'f', 7);
}

QByteArray encodeTexture(const QImage &image, bool tiled=false, bool rg=false)
{
    // TEXB0003, one tight RGBA8 or RG8 mip. No power-of-two
    // padding, premultiplication, or vertical flip for this layout.
    const auto w = image.width(), h = image.height(), size = w * h * (rg ? 2 : 4);
    QByteArray bytes("TEXV0005\0TEXI0001\0", 18);
    auto number = [&](quint32 value) {
        const quint32 le = qToLittleEndian(value);
        bytes.append(reinterpret_cast<const char *>(&le), 4);
    };
    number(rg ? 8 : 0);
    number(tiled ? 0 : 2);
    number(w); number(h);
    number(w); number(h);
    number(image.scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).pixel(0, 0) | 0xff000000u);
    bytes.append("TEXB0003\0", 9);
    number(1);
    number(0xffffffffu);
    number(1);
    number(w); number(h);
    const auto *pixels = reinterpret_cast<const char *>(image.constBits());
    QByteArray normal;
    if (rg) {
        normal.resizeForOverwrite(size);
        for (int i=0;i<w*h;++i) {
            normal[2*i]=pixels[4*i];
            normal[2*i+1]=pixels[4*i+1];
        }
        pixels=normal.constData();
    }
    QByteArray encoded(size, Qt::Uninitialized);
    const int stored = LZ4_compress_default(pixels, encoded.data(), size, size - 1);
    number(stored > 0);
    number(size);
    number(stored ? stored : size);
    bytes.append(stored ? encoded.constData() : pixels, stored ? stored : size);
    return bytes;
}

QImage readImage(const QString &path)
{
    QFile file(path);
    pkg::openAssetInput(file);
    if (file.size() > 256 * 1024 * 1024)
        throw pkg::Error("Cannot read image or file exceeds 256 MiB");
    QImageReader reader(&file);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const auto format = reader.format();
    if (format != "png" && format != "jpeg" && format != "bmp")
        throw pkg::Error("Expected a PNG, JPEG or BMP image");
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > 8192 || size.height() > 8192
        || qint64(size.width()) * size.height() > 32 * 1024 * 1024)
        throw pkg::Error("Invalid image or dimensions exceed 8192 px per side or 32 Mi pixels");
    auto image = reader.read().convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull() || (image.size() != size && image.size() != size.transposed()))
        throw pkg::Error("Cannot decode image: " + reader.errorString());
    return image;
}

QByteArray jsonBytes(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
} // namespace

QJsonObject blankScene(int width, int height, const QString &background)
{
    const QColor color(background);
    const auto clear = triple(color.redF(), color.greenF(), color.blueF());
    const QJsonObject camera{{"center", "0 0 -1"}, {"eye", "0 0 0"}, {"up", "0 1 0"}};
    const QJsonObject general{
        {"orthogonalprojection", QJsonObject{{"width", width}, {"height", height}}},
        {"clearcolor", clear}, {"clearenabled", true}, {"nearz", 0.01}, {"farz", 10000},
        {"fov", 50}, {"zoom", 1}, {"ambientcolor", "0 0 0"}, {"skylightcolor", "0.3 0.3 0.3"},
        {"cameraparallax", false}, {"camerashake", false}, {"camerafade", false},
        {"camerapreview", true}, {"bloom", false}, {"hdr", false}};
    return {{"version", 3}, {"camera", camera}, {"general", general}, {"objects", QJsonArray{}}};
}

QByteArray imageTexture(const QString &path)
{
    return encodeTexture(readImage(path));
}

QByteArray maskTexture(const QImage &pixels)
{
    if (pixels.isNull() || pixels.format()!=QImage::Format_RGBA8888 ||
        pixels.width()>8192 || pixels.height()>8192 || pixels.sizeInBytes()>128*1024*1024)
        throw pkg::Error("Invalid RGBA mask");
    return encodeTexture(pixels);
}

QByteArray effectTexture(const QImage &pixels, bool normalMap)
{
    if (pixels.isNull() || pixels.format()!=QImage::Format_RGBA8888 ||
        pixels.width()>4096 || pixels.height()>4096 || pixels.bytesPerLine()!=pixels.width()*4)
        throw pkg::Error("Invalid template texture");
    return encodeTexture(pixels,true,normalMap);
}

ObjectId availableObjectId(const Document &doc)
{
    // Layer, effect and pass IDs share a namespace. Include nested components
    // in documents produced by other editors too.
    qint64 largest = 0;
    auto visit = [&](auto &&self, const QJsonValue &v) -> void {
        if (v.isObject()) {
            const auto obj = v.toObject();
            largest = qMax(largest, obj.value("id").toInteger());
            for (const auto &child : obj) self(self, child);
        } else if (v.isArray()) {
            for (const auto &child : v.toArray()) self(self, child);
        }
    };
    visit(visit, doc.get({}, "/objects"));
    if (largest >= std::numeric_limits<int>::max() - 1024) return {};
    return largest + 1;
}

qint64 nextObjectId(const Document &doc)
{
    auto id=availableObjectId(doc);
    if (!id) throw pkg::Error("Scene IDs exhausted");
    return *id;
}

QString replacementTarget(Document &doc,qint64 id)
{
    if (doc.locked(id)) throw pkg::Error("Layer is locked");
    const auto obj=doc.get(id,"").toObject();
    const auto value=obj.value("image");
    const auto path=value.isObject() ? value.toObject().value("value").toString() : value.toString();
    if (path.isEmpty() || path.startsWith("models/util/",Qt::CaseInsensitive))
        throw pkg::Error("Expected a replaceable image layer");
    return path;
}

VisualPaths visualPaths(Document &doc, const QString &prefix, qint64 id)
{
    // Reserve unresolved names as well. A new private asset must never repair
    // another layer by coincidence, even if that layer is locked.
    QSet<QString> occupied;
    for (const auto &entry : doc.assets().entries()) occupied.insert(entry.path.toCaseFolded());
    const auto links=AssetCatalog(doc).list().value("links").toArray();
    for (const auto &v : links) occupied.insert(v.toObject().value("path").toString().toCaseFolded());
    const auto base=prefix+QString::number(id);
    for (int suffix=0;;++suffix) {
        const auto stem=suffix ? base+"_"+QString::number(suffix) : base;
        const auto model="models/"+stem+".json";
        const auto material="materials/"+stem+".json";
        const auto texture="materials/"+stem+".tex";
        if (!occupied.contains(model) && !occupied.contains(material) && !occupied.contains(texture))
            return {stem,model,material,texture};
    }
}

void assignVisual(Document &doc,ObjectId replace,const QJsonObject &layer,
                  const QMap<QString,QByteArray> &files,const pkg::FilePayloads &streams)
{
    if (!replace) {
        doc.appendLayer(layer,files,streams);
        return;
    }
    // Never mutate a model or material shared by another layer.
    const auto previous=replacementTarget(doc,*replace);
    const auto target=doc.get(*replace,"").toObject();
    if (rig::referencesMesh(doc,previous))
        throw pkg::Error("无法用视频替换已有网格的图片，请将视频导入为新图层。");
    if (!target.value("animationlayers").toArray().isEmpty())
        throw pkg::Error("无法确认此图层的动画网格。请检查骨骼资源后再替换素材。");
    if (target.value("size").isObject()) throw pkg::Error("Expected an image layer with unbound size");
    doc.design(*replace,{{"image",layer.value("image")},{"size",layer.value("size")}},files,streams);
}

QJsonObject importImage(Document &doc, const QString &path, const QString &name, ObjectId replace)
{
    const QString label = name.isEmpty() ? QFileInfo(path).completeBaseName() : name.trimmed();
    if (label.isEmpty() || label.size() > 255 || label.contains(QChar::Null))
        throw pkg::Error("Invalid layer name");
    const auto id = replace ? *replace : nextObjectId(doc);
    const auto image = readImage(path);
    if (replace && rig::referencesMesh(doc,replacementTarget(doc,id))) return rig::retexture(doc,id,image);
    const auto w = image.width(), h = image.height();
    const auto projection = doc.get({}, "").toObject().value("general").toObject()
                                .value("orthogonalprojection").toObject();
    const int cw = projection.value("width").toInt(1920), ch = projection.value("height").toInt(1080);
    if (cw <= 0 || ch <= 0) throw pkg::Error("Invalid canvas dimensions");
    const double scale = qMin(1., qMin(double(cw) / w, double(ch) / h));

    const auto [stem,model,material,texture]=visualPaths(doc,"wpe_image_",id);

    const QJsonObject pass{{"shader", "genericimage4"}, {"textures", QJsonArray{stem}},
                           {"blending", "translucent"}, {"cullmode", "nocull"}, {"combos", QJsonObject{}},
                           {"depthtest", "disabled"}, {"depthwrite", "disabled"}};
    const QMap<QString, QByteArray> files{
        {model, jsonBytes({{"material", material}, {"autosize", true}})},
        {material, jsonBytes({{"passes", QJsonArray{pass}}})}, {texture, encodeTexture(image)}};
    assignVisual(doc,replace,{{"id", id}, {"image", model}, {"name", label}, {"castshadow", false},
                     {"origin", triple(cw / 2., ch / 2., 0)}, {"scale", triple(scale, scale, 1)},
                     {"size", QString("%1 %2").arg(w).arg(h)}}, files);
    return {{"id", id}, {"name", label}, {"texture", texture}, {"material", material},
            {"model", model}, {"width", w}, {"height", h}, {"scale", scale}};
}
} // namespace wpe::scene
