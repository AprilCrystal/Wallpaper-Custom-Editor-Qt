// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "document.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <cmath>
#include <utility>

namespace wpe::scene {
using pkg::Error;
namespace {
constexpr qint64 MaxDocument = 32 * 1024 * 1024;
const QString SceneFile = QStringLiteral("scene.json");

qint64 integerId(QJsonValue value)
{
    const auto id = value.toInteger(-1);
    if (id < 0)
        throw Error("Expected a non-negative integer object ID");
    return id;
}

QString kind(const QJsonObject &obj)
{
    for (const auto &key : {"image", "particle", "text", "sound", "camera", "model", "path"}) {
        if (obj.contains(key) && !obj.value(key).isNull())
            return key;
    }
    return "group";
}

QString controlName(const QJsonValue &user)
{
    return user.isString() ? user.toString() : user.toObject().value("name").toString();
}

bool scalar(const QJsonValue &value)
{
    return value.isString() || value.isBool() || (value.isDouble() && std::isfinite(value.toDouble()));
}

void checkVector(const QString &field, const QJsonValue &old, const QJsonValue &value)
{
    static const QSet<QString> vectors{"origin", "angles", "scale", "color", "size", "parallaxDepth"};
    if (!vectors.contains(field) || !old.isString())
        return;
    const auto parts = value.toString().simplified().split(' ');
    if (parts.size() != old.toString().simplified().split(' ').size())
        throw Error("Wrong vector length for " + field);
    for (const auto &part : parts) {
        bool ok;
        const auto number = part.toDouble(&ok);
        if (!ok || !std::isfinite(number))
            throw Error("Expected finite vector components for " + field);
    }
}
} // namespace

Document::Document(const QString &source, const QString &project)
{
    const QFileInfo input(source);
    QString package = input.absoluteFilePath();
    const QDir base = input.isDir() ? QDir(package) : input.absoluteDir();
    if (input.isDir()) {
        // Snapshot through the validated PKG workspace reader. The temporary
        // directory outlives the archive handle and is removed on close.
        m_workspace = std::make_unique<QTemporaryDir>();
        if (!m_workspace->isValid())
            throw Error(m_workspace->errorString());
        package = m_workspace->filePath("snapshot.pkg");
        pkg::pack(input.absoluteFilePath(), package);
    } else {
        pkg::checkInputFile(package);
    }
    m_archive = std::make_unique<pkg::Archive>(package);
    m_raw = m_archive->readEntry(SceneFile, MaxDocument);
    m_scene = json::object(m_raw, SceneFile);
    buildTree();

    const QString meta = project.isEmpty() ? base.filePath("project.json") : project;
    if (!project.isEmpty() || QFileInfo::exists(meta)) {
        pkg::checkInputFile(meta);
        QFile file(meta);
        if (!file.open(QIODevice::ReadOnly) || file.size() > MaxDocument)
            throw Error("Cannot read project metadata or document too large");
        const auto bytes = file.read(MaxDocument + 1);
        if (bytes.size() != file.size() || bytes.size() > MaxDocument)
            throw Error("Incomplete project metadata");
        m_project = json::object(bytes, "project.json");
    }
}

void Document::buildTree()
{
    if (!m_scene.value("objects").isArray())
        throw Error("scene.json requires an objects array");
    const auto objects = m_scene.value("objects").toArray();
    for (const auto &value : objects) {
        const auto id = integerId(value.toObject().value("id"));
        if (m_order.contains(id))
            throw Error("Duplicate object ID: " + QString::number(id));
        m_order.insert(id, m_nodes.size());
        m_nodes.append(Node{id, -1, -1, {}});
    }
    for (int i = 0; i < objects.size(); ++i) {
        const auto obj = objects[i].toObject();
        Node &node = m_nodes[i];
        if (obj.contains("parent"))
            node.parent = order(integerId(obj.value("parent")));
        auto &siblings = node.parent < 0 ? m_roots : m_nodes[node.parent].children;
        node.row = siblings.size();
        siblings.append(i);
    }
    QList<int> reachable = m_roots;
    for (qsizetype i = 0; i < reachable.size(); ++i)
        reachable.append(m_nodes.at(reachable.at(i)).children);
    if (reachable.size() != m_nodes.size())
        throw Error("Cyclic object hierarchy");
}

int Document::order(qint64 id) const
{
    const auto i = m_order.value(id, -1);
    if (i < 0)
        throw Error("Unknown object ID: " + QString::number(id));
    return i;
}

QJsonObject Document::layer(int i) const
{
    return m_scene.value("objects").toArray().at(i).toObject();
}

QModelIndex Document::modelIndex(int i) const
{
    return i < 0 ? QModelIndex() : createIndex(m_nodes.at(i).row, 0, quintptr(i));
}

QModelIndex Document::index(int row, int column, const QModelIndex &parent) const
{
    if (column || row < 0 || row >= rowCount(parent))
        return {};
    return modelIndex(parent.isValid() ? m_nodes.at(parent.internalId()).children.at(row) : m_roots.at(row));
}

QModelIndex Document::parent(const QModelIndex &child) const
{
    if (!child.isValid() || child.model() != this)
        return {};
    return modelIndex(m_nodes.at(child.internalId()).parent);
}

int Document::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid())
        return m_roots.size();
    if (parent.model() != this || parent.column() != 0)
        return 0;
    return m_nodes.at(parent.internalId()).children.size();
}

QVariant Document::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.model() != this)
        return {};
    const int i = int(index.internalId());
    switch (role) {
    case Qt::DisplayRole: return layer(i).value("name").toString();
    case IdRole: return m_nodes.at(i).id;
    case OrderRole: return i;
    case KindRole: return kind(layer(i));
    default: return {};
    }
}

QJsonObject Document::status() const
{
    return {{"objects", m_nodes.size()}, {"roots", m_roots.size()},
            {"packageVersion", m_archive->version()}, {"sceneVersion", m_scene.value("version")},
            {"hasProject", m_project.has_value()}, {"controls", controls().size()},
            {"dirty", dirty()}, {"canUndo", m_history.canUndo()}, {"canRedo", m_history.canRedo()},
            {"undoCount", m_history.index()}, {"redoCount", m_history.count() - m_history.index()}};
}

QJsonObject Document::tree() const
{
    auto ids = [this](const QList<int> &indexes) {
        QJsonArray values;
        for (int i : indexes)
            values.append(m_nodes.at(i).id);
        return values;
    };
    QJsonArray nodes;
    for (int i = 0; i < m_nodes.size(); ++i) {
        const auto &node = m_nodes[i];
        const auto obj = layer(i);
        nodes.append(QJsonObject{{"id", node.id}, {"order", i}, {"name", obj.value("name")},
                                 {"kind", kind(obj)}, {"parent", obj.value("parent")},
                                 {"children", ids(node.children)}});
    }
    return {{"roots", ids(m_roots)}, {"nodes", nodes}};
}

QJsonObject Document::controls() const
{
    if (!m_project)
        return {};
    return m_project->value("general").toObject().value("properties").toObject();
}

QStringList Document::resolve(ObjectId id, const QString &pointer, bool edit) const
{
    auto path = json::splitPointer(pointer);
    if (edit) {
        if (path.isEmpty() || (id && (path.first() == "id" || path.first() == "parent")) ||
            (!id && path.first() != "general" && path.first() != "camera"))
            throw Error("Edit an object property, camera or general setting, not an identity or hierarchy field");
        for (const auto &token : std::as_const(path)) {
            if (token == "id" || token == "parent" || token == "user" || token == "script" ||
                token == "scriptproperties" || token == "animation" || token == "value")
                throw Error("Edit the property itself, not its binding metadata");
        }
    }
    if (id)
        path = QStringList{"objects", QString::number(order(*id))} + path;
    return path;
}

QJsonValue Document::get(ObjectId id, const QString &pointer) const
{
    return json::at(m_scene, resolve(id, pointer));
}

QJsonArray Document::bindings(ObjectId id) const
{
    QJsonArray result;
    const auto properties = controls();
    auto visit = [&](auto &self, QJsonValue value, ObjectId owner, const QString &path) -> void {
        if (value.isArray()) {
            const auto array = value.toArray();
            for (int i = 0; i < array.size(); ++i)
                self(self, array.at(i), owner, path + '/' + QString::number(i));
        } else if (value.isObject()) {
            const auto obj = value.toObject();
            if (obj.contains("value") && (obj.contains("user") || obj.contains("script") || obj.contains("animation"))) {
                QJsonObject binding{{"path", path}, {"value", obj.value("value")},
                                    {"script", obj.contains("script")}, {"animation", obj.contains("animation")}};
                if (owner)
                    binding.insert("id", *owner);
                if (obj.contains("user")) {
                    const auto user = obj.value("user");
                    const auto key = controlName(user);
                    binding.insert("user", user);
                    binding.insert("control", key);
                    binding.insert("resolution", !m_project ? "noProject" :
                                   properties.contains(key) ? "resolved" : "missing");
                }
                result.append(binding);
                return;
            }
            for (auto it = obj.begin(); it != obj.end(); ++it)
                self(self, it.value(), owner, path + '/' + json::escape(it.key()));
        }
    };
    if (id) {
        visit(visit, layer(order(*id)), id, {});
    } else {
        for (const auto &node : m_nodes)
            visit(visit, layer(order(node.id)), node.id, {});
        for (const auto &key : {"general", "camera"})
            visit(visit, m_scene.value(key), {}, "/" + QString(key));
    }
    return result;
}

class Document::Edit final : public QUndoCommand {
public:
    Edit(Document &doc, json::Patch patch, int layer, const QString &text)
        : QUndoCommand(text), doc(doc), patch(std::move(patch)), layer(layer) {}
    void undo() override { doc.apply(patch, false, layer); }
    void redo() override { doc.apply(patch, true, layer); }
private:
    Document &doc;
    json::Patch patch;
    int layer;
};

void Document::apply(const json::Patch &patch, bool forward, int i)
{
    const auto &before = forward ? patch.before : patch.after;
    const auto &after = forward ? patch.after : patch.before;
    m_raw.replace(patch.offset, before.size(), after);
    m_scene = QJsonDocument::fromJson(m_raw).object();
    if (i >= 0) {
        const auto index = modelIndex(i);
        emit dataChanged(index, index);
    }
}

void Document::change(const QStringList &path, const QJsonValue &value, const QString &label)
{
    if (json::at(m_scene, path) == value)
        return;
    const auto patch = json::replacement(m_raw, path, value);
    if (m_raw.size() - patch.before.size() + patch.after.size() > MaxDocument)
        throw Error("Edited scene exceeds document limit");
    auto candidate = m_raw;
    candidate.replace(patch.offset, patch.before.size(), patch.after);
    if (json::at(json::object(candidate, SceneFile), path) != value)
        throw Error("Ambiguous or non-round-trippable JSON property");
    const int i = path.first() == "objects" ? path[1].toInt() : -1;
    m_history.push(new Edit(*this, patch, i, label));
}

void Document::set(ObjectId id, const QString &pointer, const QJsonValue &value)
{
    auto path = resolve(id, pointer, true);
    const auto field = path.last();
    auto old = json::at(m_scene, path);
    if (old.isObject() && old.toObject().contains("value")) {
        path.append("value");
        old = old.toObject().value("value");
    }
    if (!scalar(value) || old.type() != value.type())
        throw Error("Expected a scalar of the existing property type");
    checkVector(field, old, value);
    change(path, value, "Set " + pointer);
}

void Document::bind(ObjectId id, const QString &pointer, const QJsonValue &user)
{
    const auto path = resolve(id, pointer, true);
    const auto old = json::at(m_scene, path);
    QJsonObject wrapper = old.toObject();
    if (scalar(old))
        wrapper.insert("value", old);
    if (!scalar(wrapper.value("value")))
        throw Error("Only scalar properties support user bindings");
    if (user.isNull()) {
        if (!wrapper.contains("user"))
            return;
        wrapper.remove("user");
    } else {
        const auto key = controlName(user);
        if (key.isEmpty() || !controls().contains(key))
            throw Error("Unknown project control: " + key);
        wrapper.insert("user", user);
    }
    change(path, wrapper.size() == 1 ? wrapper.value("value") : QJsonValue(wrapper), "Bind " + pointer);
}

void Document::undo()
{
    if (!m_history.canUndo())
        throw Error("No edit to undo");
    m_history.undo();
}

void Document::redo()
{
    if (!m_history.canRedo())
        throw Error("No edit to redo");
    m_history.redo();
}

void Document::save(const QString &newPackage)
{
    m_archive->saveWithEntry(SceneFile, m_raw, newPackage);
    m_history.setClean();
}
} // namespace wpe::scene
