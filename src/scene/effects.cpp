// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "effects.h"
#include "effectlibrary.h"
#include "assets.h"
#include "authoring.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace wpe::scene {
namespace {
using pkg::Error;

// These native single-pass effects need no painted mask or user texture.
// A name is only a candidate. Validate the selected installation on every load.
const QMap<QString, QString> titles{
    {"scroll", "滚动"}, {"tint", "着色"}, {"pulse", "脉冲"}, {"opacity", "不透明度"},
    {"transform", "变换"}, {"spin", "旋转"}, {"twirl", "扭曲"}, {"skew", "倾斜"},
    {"filmgrain", "胶片颗粒"}, {"fisheye", "鱼眼"}, {"colorkey", "色键"},
    {"edgedetection", "边缘检测"}, {"perspective", "透视"}, {"vhs", "录像带"}, {"shake", "摇动"}
};

const QMap<QString, QString> labels{
    {"speedx", "水平速度"}, {"speedy", "垂直速度"}, {"repeat", "平铺倍率 (X Y)"},
    {"alpha", "不透明度"}, {"color", "颜色 (R G B)"}, {"tintlow", "低值颜色 (R G B)"},
    {"tinthigh", "高值颜色 (R G B)"}, {"amount", "幅度"}, {"speed", "速度"},
    {"bounds", "上下限"}, {"phase", "相位"}, {"power", "幂次"}, {"exponent", "指数"},
    {"noisespeed", "噪声速度"}, {"noiseamount", "噪声强度"}, {"strength", "强度"},
    {"center", "中心 (X Y)"}, {"offset", "偏移 (X Y)"}, {"scale", "缩放"},
    {"size", "大小"}, {"ratio", "比例"}, {"angle", "角度 (弧度)"}, {"feather", "羽化"},
    {"friction", "阻尼"}, {"distortion", "畸变"}, {"fuzziness", "模糊度"}, {"tolerance", "容差"},
    {"brightness", "亮度"}, {"outlinecolor", "轮廓颜色"}, {"outlinecolorbg", "背景颜色"},
    {"detectthreshold", "检测阈值"}, {"detectmultiply", "检测倍率"}, {"top", "顶部"},
    {"bottom", "底部"}, {"left", "左侧"}, {"right", "右侧"}, {"point0", "顶点 1"},
    {"point1", "顶点 2"}, {"point2", "顶点 3"}, {"point3", "顶点 4"},
    {"chromatic", "色差"}, {"artifacts", "杂讯"}, {"tracking", "磁迹跟踪"},
    {"distortionspeed", "畸变速度"}, {"distortionstrength", "畸变强度"}, {"distortionwidth", "畸变宽度"}
};

constexpr qint64 MaxFile = 1024 * 1024;

QString effectDirectory(const QString &selected)
{
    if (selected.trimmed().isEmpty()) throw Error("Select an assets directory first");
    const auto assets = AssetCatalog::libraryDirectory(selected);
    return AssetCatalog::libraryDirectory(QDir(assets).filePath("effects"));
}

QByteArray readFile(const QString &directory, const QString &relative)
{
    const auto path = QDir(directory).filePath(relative);
    QFile file(path);
    pkg::openAssetInput(file);
    if (QDir(directory).relativeFilePath(QFileInfo(path).canonicalFilePath()) != relative)
        throw Error("Unexpected effect dependency path: " + relative);
    if (file.size() < 1 || file.size() > MaxFile)
        throw Error("Cannot read effect file or file exceeds 1 MiB: " + relative);
    const auto data = file.read(MaxFile + 1);
    if (data.size() != file.size() || data.size() > MaxFile || !data.isValidUtf8() || data.contains('\0'))
        throw Error("Expected a complete UTF-8 effect file: " + relative);
    return data;
}

struct Parameter {
    QJsonObject description;
    int components;

    QJsonValue validate(const QJsonValue &value) const
    {
        const auto key = description.value("name").toString();
        auto check = [&](double number) {
            if (!std::isfinite(number) ||
                (description.contains("min") && number < description.value("min").toDouble()) ||
                (description.contains("max") && number > description.value("max").toDouble()))
                throw Error("Effect parameter out of range: " + key);
        };
        if (components == 1) {
            if (!value.isDouble()) throw Error("Expected numeric effect parameter: " + key);
            check(value.toDouble());
            return value;
        }
        const auto vector = value.toString().simplified();
        const auto parts = vector.split(' ');
        if (parts.size() != components)
            throw Error(QString("Expected %1 vector components for %2").arg(components).arg(key));
        for (const auto &part : parts) {
            bool ok = false;
            const double number = part.toDouble(&ok);
            if (!ok) throw Error("Invalid vector component for " + key);
            check(number);
        }
        return vector;
    }
};

struct Template {
    QMap<QString, QByteArray> files;
    QList<Parameter> parameters;
    QJsonObject combos;

    // Read the native material keys and limits, not the names of GLSL variables.
    void inspect(const QByteArray &shader, const QString &name)
    {
        static const QRegularExpression uniform(
            R"(^uniform\s+(float|vec[234])\s+\w+\s*;\s*//\s*(\{.*\})$)");
        static const QRegularExpression combo(R"(^//\s*\[COMBO\]\s*(\{.*\})$)");
        for (const auto &raw : shader.split('\n')) {
            const auto line = QString::fromUtf8(raw).trimmed();
            const auto flag = combo.match(line);
            if (flag.hasMatch()) {
                const auto meta = json::object(flag.captured(1).toUtf8(), name);
                const auto key = meta.value("combo").toString();
                if (!key.isEmpty() && meta.value("default").isDouble())
                    combos.insert(key, meta.value("default"));
                continue;
            }
            const auto declaration = uniform.match(line);
            if (!declaration.hasMatch()) continue;
            const auto meta = json::object(declaration.captured(2).toUtf8(), name);
            const auto key = meta.value("material").toString();
            // Audio and noise switches stay at the original preset's defaults.
            if (!labels.contains(key) || meta.value("hidden").toBool() ||
                ((name == "spin" || name == "twirl") && key.startsWith("noise"))) continue;
            const auto type = declaration.captured(1);
            const int components = type == "float" ? 1 : type.right(1).toInt();
            const auto value = meta.value("default");
            auto text = meta.value("label").toString();
            if (text.isEmpty() || text.startsWith("ui_editor_")) text = labels.value(key);
            QJsonObject field{{"name", key}, {"label", text}, {"value", value}};
            if (meta.contains("range")) {
                const auto range = meta.value("range").toArray();
                if (range.size() != 2 || !range[0].isDouble() || !range[1].isDouble() ||
                    range[0].toDouble() > range[1].toDouble())
                    throw Error("Invalid native parameter range: " + key);
                field.insert("min", range[0]);
                field.insert("max", range[1]);
            }
            Parameter parameter{field, components};
            parameter.validate(value);
            // Shared uniforms can occur in both stages. Keep the vertex declaration.
            const auto found = std::find_if(parameters.cbegin(), parameters.cend(), [&](const auto &p) {
                return p.description.value("name").toString() == key;
            });
            if (found == parameters.cend()) parameters.append(parameter);
            else if (found->components != components || found->description.value("value") != value ||
                     found->description.value("min") != field.value("min") ||
                     found->description.value("max") != field.value("max"))
                throw Error("Inconsistent effect parameter: " + key);
        }
    }
};

Template load(const QString &root, const QString &name)
{
    if (!titles.contains(name)) throw Error("Unsupported native effect: " + name);
    const auto directory = QDir(root).filePath(name);
    const auto material = "materials/effects/" + name + ".json";
    const auto shader = "effects/" + name;
    const auto vertex = "shaders/" + shader + ".vert";
    const auto fragment = "shaders/" + shader + ".frag";
    Template result;
    const auto definition = readFile(directory, "effect.json");
    const auto spec = json::object(definition, "effect.json");
    const auto passes = spec.value("passes").toArray();
    const auto deps = spec.value("dependencies").toArray();
    // Never treat paths from a manifest as arbitrary filesystem paths. The
    // original template lives under effects/<name>, its files map to PKG root.
    const auto version = spec.value("version").toInt();
    if ((version != 1 && version != 2) || spec.value("name").toString().isEmpty() ||
        passes.size() != 1 || passes.first().toObject() != QJsonObject{{"material", material}} ||
        deps.size() != 3 || !deps.contains(material) || !deps.contains(vertex) || !deps.contains(fragment))
        throw Error("Incompatible effect definition or dependency list: " + name);
    result.files.insert(shader + "/effect.json", definition);
    const auto data = readFile(directory, material);
    const auto mat = json::object(data, material);
    const auto steps = mat.value("passes").toArray();
    if (steps.size() != 1 || steps.first().toObject().value("shader").toString() != shader ||
        steps.first().toObject().contains("textures") || mat.contains("dependencies"))
        throw Error("Unsupported effect material: " + material);
    result.files.insert(material, data);
    for (const auto &path : {vertex, fragment}) {
        const auto bytes = readFile(directory, path);
        result.inspect(bytes, name);
        result.files.insert(path, bytes);
    }
    if (result.parameters.isEmpty()) throw Error("No compatible native effect parameters: " + name);
    return result;
}
} // namespace

QJsonArray effectTemplates(const QString &root)
{
    const auto directory = effectDirectory(root);
    QJsonArray result;
    for (auto it = titles.cbegin(); it != titles.cend(); ++it) {
        if (!QFileInfo::exists(QDir(directory).filePath(it.key()))) continue;
        try {
            const auto effect = load(directory, it.key());
            QJsonArray fields;
            for (const auto &p : effect.parameters) fields.append(p.description);
            result.append(QJsonObject{{"name", it.key()}, {"title", it.value()}, {"parameters", fields}});
        } catch (const Error &) {
            // A broken, linked or incompatible template must not hide valid siblings.
        }
    }
    const auto &more=additionalEffects();
    for (auto it=more.cbegin(); it!=more.cend(); ++it) {
        if (!QFileInfo::exists(QDir(directory).filePath(it.key()))) continue;
        try {
            const auto bundle=loadAdditionalEffect(directory,it.key());
            result.append(QJsonObject{{"name",it.key()},{"title",it.value()},{"parameters",QJsonArray{}},
                                      {"passCount",bundle.passes.size()},{"routes",bundle.routes},{"fbos",bundle.buffers}});
        } catch (const Error &) {
            // A linked or corrupt sibling cannot suppress the rest of the list.
        }
    }
    return result;
}

QJsonObject addEffect(Document &doc, qint64 id, const QString &root, const QString &name,
                      const QJsonObject &parameters)
{
    const auto layer = doc.get(id, "").toObject();
    auto image = layer.value("image");
    if (image.isObject()) image = image.toObject().value("value");
    auto text=layer.value("text");
    if (text.isObject()) text=text.toObject().value("value");
    if (image.toString().isEmpty() && !text.isString()) throw Error("Select an image or text layer for the effect");
    if (layer.contains("effects") && !layer.value("effects").isArray())
        throw Error("Expected an effects array on the layer");

    const auto folder=effectDirectory(root);
    Template effect;
    QJsonArray states;
    if (additionalEffects().contains(name)) {
        auto bundle=loadAdditionalEffect(folder,name);
        states=bundle.passes;
        effect.files=std::move(bundle.files);
    } else effect=load(folder,name);
    QJsonObject constants;
    for (const auto &p : effect.parameters) {
        const auto key = p.description.value("name").toString();
        const auto supplied = parameters.value(key);
        const auto value = supplied.isUndefined() ? p.description.value("value") : supplied;
        constants.insert(key, p.validate(value));
    }
    for (auto it = parameters.begin(); it != parameters.end(); ++it)
        if (!constants.contains(it.key())) throw Error("Unknown effect parameter: " + it.key());

    // Reuse only byte-identical components. Do not replace an existing version.
    for (const auto &entry : doc.assets().entries()) {
        const auto key = entry.path.normalized(QString::NormalizationForm_C).toCaseFolded();
        auto it = effect.files.find(key);
        if (it == effect.files.end()) continue;
        if (entry.path != key || entry.size != it.value().size() ||
            doc.assets().readEntry(entry.path, it.value().size()) != it.value())
            throw Error("Effect dependency conflicts with a project file: " + entry.path);
        effect.files.erase(it);
    }
    const auto index = layer.value("effects").toArray().size();
    const auto instanceId = nextObjectId(doc);
    if (states.isEmpty()) {
        QJsonObject pass{{"constantshadervalues",constants}};
        if (!effect.combos.isEmpty()) pass.insert("combos",effect.combos);
        states.append(pass);
    }
    for (int i=0;i<states.size();++i) {
        auto state=states.at(i).toObject();
        state.insert("id",instanceId+1+i);
        states.replace(i,state);
    }
    const QJsonObject instance{{"id", instanceId}, {"file", "effects/" + name + "/effect.json"},
                               {"name", ""}, {"visible", true}, {"passes", states}};
    doc.appendEffect(id, instance, effect.files);
    return {{"id", id}, {"index", index}, {"name", name}, {"effectId", instanceId},
            {"passId", instanceId + 1}, {"parameters", constants}, {"addedFiles", effect.files.size()}};
}
} // namespace wpe::scene
