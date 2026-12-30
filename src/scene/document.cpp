// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "document.h"
#include "authoring.h"
#include "audio.h"
#include "blend.h"
#include "properties.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <utility>

namespace wpe::scene {
using pkg::Error;
namespace {
constexpr qint64 MaxDocument = 32 * 1024 * 1024;
const QString SceneFile = QStringLiteral("scene.json");

// A title, text layer or material name can contain the API name too.
bool declaresAudio(const QJsonValue &value)
{
    if (value.isObject()) {
        const auto data=value.toObject();
        static const QRegularExpression registration(R"(\bengine\s*\.\s*registerAudioBuffers\s*\()");
        if (registration.match(data.value("script").toString()).hasMatch()) return true;
        for (const auto &child : data)
            if (declaresAudio(child)) return true;
    } else if (value.isArray()) {
        for (const auto &child : value.toArray())
            if (declaresAudio(child)) return true;
    }
    return false;
}

QString projectTitle(const QString &requested)
{
    const auto name = requested.trimmed();
    if (name.isEmpty() || std::any_of(requested.cbegin(), requested.cend(), [](QChar ch) {
            return ch.category() == QChar::Other_Control;
        }))
        throw Error("Expected a non-blank project title without control characters");
    return name;
}

QJsonObject readMetadata(const QString &path)
{
    pkg::checkInputFile(path);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MaxDocument)
        throw Error("Cannot read project metadata or document too large");
    const auto bytes = file.read(MaxDocument + 1);
    if (bytes.size() != file.size() || bytes.size() > MaxDocument)
        throw Error("Incomplete project metadata");
    return json::object(bytes, "project.json");
}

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
    const bool directory = input.isDir();
    const bool descriptor = !directory && input.fileName().compare("project.json", Qt::CaseInsensitive) == 0;
    QString package = input.absoluteFilePath();
    const QDir base = directory ? QDir(package) : input.absoluteDir();
    const auto descriptorPath = descriptor ? package : base.filePath("project.json");
    if (directory || descriptor) {
        if (descriptor) pkg::checkInputFile(descriptorPath);
        // Never resolve metadata's "file" or "preview" against the host.
        // Both supported manifest layouts are snapshotted through pkg::pack.
        const QFileInfo manifest(base.filePath("wpe-package.json"));
        if (manifest.exists() || manifest.isSymLink()) {
            m_workspace = std::make_unique<QTemporaryDir>();
            if (!m_workspace->isValid())
                throw Error(m_workspace->errorString());
            package = m_workspace->filePath("snapshot.pkg");
            pkg::pack(base.absolutePath(), package);
        } else {
            // Video and web projects have no scene archive. Diagnose the
            // declared type without following any path from the descriptor.
            m_project = readMetadata(descriptorPath);
            const auto type = m_project->value("type").toString().trimmed().toLower();
            if (type=="web")
                throw Error("Unsupported web project for scene_open. Use wallpaper_open with type=web");
            if (type == "video")
                throw Error("Unsupported " + type + " project: open a Scene wallpaper in WPE");
            package = base.filePath("scene.pkg");
        }
        m_inputDirectory = base.canonicalPath();
        if (m_inputDirectory.isEmpty()) throw Error("Invalid input directory");
    }
    pkg::checkInputFile(package);
    m_archive = std::make_unique<pkg::Archive>(package);
    m_raw = m_archive->readEntry(SceneFile, MaxDocument);
    m_scene = json::object(m_raw, SceneFile);
    buildTree();

    const QString meta = project.isEmpty() ? descriptorPath : project;
    if (!project.isEmpty() || (!m_project && QFileInfo::exists(meta)))
        m_project = readMetadata(meta);
    m_originalControls=controls();
}

Document::Document(const QString &title, int width, int height, const QString &background)
    : m_newTitle(projectTitle(title))
{
    if (width < 16 || width > 8192 || height < 16 || height > 8192)
        throw Error("Scene width and height must each be 16 to 8192 pixels");
    static const QRegularExpression rgb(R"(\A#[0-9a-fA-F]{6}\z)");
    if (!rgb.match(background).hasMatch())
        throw Error("Expected a background color in #rrggbb format");
    m_project = QJsonObject{{"type", "scene"}, {"file", SceneFile}, {"title", m_newTitle},
                            {"general", QJsonObject{{"properties", QJsonObject{}}}}};
    if (QJsonDocument(*m_project).toJson(QJsonDocument::Compact).size() > MaxDocument)
        throw Error("Project title too long");
    m_scene = blankScene(width, height, background);
    m_raw = QJsonDocument(m_scene).toJson(QJsonDocument::Indented);
    m_archive = std::make_unique<pkg::Archive>("PKGV0024", m_raw);
    buildTree();
}

void Document::buildTree()
{
    if (!m_scene.value("objects").isArray())
        throw Error("scene.json requires an objects array");
    m_nodes.clear();
    m_order.clear();
    m_roots.clear();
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

class Document::ControlEdit final : public QUndoCommand {
public:
    ControlEdit(Document &document,const QJsonObject &next)
        : QUndoCommand("Edit project properties"),doc(document),before(doc.m_project),after(next) {}
    void redo() override { doc.m_project=after; ++doc.m_editStamp; }
    void undo() override { doc.m_project=before; ++doc.m_editStamp; }
private:
    Document &doc;
    std::optional<QJsonObject> before;
    QJsonObject after;
};

void Document::commitControls(const QJsonObject &next)
{
    if (controls()==next) return;
    auto project=m_project.value_or(QJsonObject{{"type","scene"},{"file",SceneFile}});
    if (project.contains("general") && !project.value("general").isObject()) throw Error("Invalid project general");
    auto general=project.value("general").toObject();
    if (general.contains("properties") && !general.value("properties").isObject()) throw Error("Invalid project properties");
    general.insert("properties",next);
    project.insert("general",general);
    if (QJsonDocument(project).toJson(QJsonDocument::Compact).size()>MaxDocument) throw Error("Project metadata too large");
    m_history.push(new ControlEdit(*this,project));
}

void Document::setControlValues(const QJsonObject &values)
{
    commitControls(changedControls(controls(),values));
}

QJsonObject Document::status() const
{
    return {{"objects", m_nodes.size()}, {"roots", m_roots.size()},
            {"packageVersion", m_archive->version()}, {"sceneVersion", m_scene.value("version")},
            {"hasProject", m_project.has_value()}, {"controls", controls().size()},
            {"requiresProject",requiresProject()},
            {"undoProperties",m_history.canUndo() && dynamic_cast<const ControlEdit *>(m_history.command(m_history.index()-1))!=nullptr},
            {"redoProperties",m_history.canRedo() && dynamic_cast<const ControlEdit *>(m_history.command(m_history.index()))!=nullptr},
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
                                 {"locked", locked(node.id)}, {"children", ids(node.children)}});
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
        if (id && (locked(*id) || path.value(0)=="locktransforms"))
            throw Error("Use layer_lock to unlock this layer before editing");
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
    Edit(Document &doc, QList<json::Patch> patches, int layer, const QString &text,
         std::optional<pkg::Archive::Tail> tail)
        : QUndoCommand(text), doc(doc), patches(std::move(patches)), layer(layer), tail(std::move(tail)) {}
    void undo() override { doc.apply(patches, false, layer, tail); }
    void redo() override { doc.apply(patches, true, layer, tail); }
private:
    Document &doc;
    QList<json::Patch> patches;
    int layer;
    std::optional<pkg::Archive::Tail> tail;
};

void Document::apply(const QList<json::Patch> &patches, bool forward, int i,
                     const std::optional<pkg::Archive::Tail> &tail)
{
    if (i <= -2 || tail) beginResetModel();
    if (tail) tail->apply(forward);
    if (forward) {
        for (const auto &p : patches)
            m_raw.replace(p.offset, p.before.size(), p.after);
    } else {
        for (auto it = patches.crbegin(); it != patches.crend(); ++it)
            m_raw.replace(it->offset, it->after.size(), it->before);
    }
    m_scene = QJsonDocument::fromJson(m_raw).object();
    ++m_editStamp;
    if (tail || i == -3) {
        buildTree();
        ++m_revision;
        endResetModel();
    } else if (i == -2) endResetModel();
    else if (i >= 0) {
        const auto index = modelIndex(i);
        emit dataChanged(index, index);
    }
}

void Document::change(const QStringList &path, const QJsonValue &value, const QString &label)
{
    if (json::at(m_scene, path) == value)
        return;
    commit(path, value, {json::replacement(m_raw, path, value)}, label);
}

void Document::commit(const QStringList &path, const QJsonValue &expected, QList<json::Patch> patches,
                      const QString &label, const QMap<QString, QByteArray> *files, bool structural,
                      const pkg::FilePayloads &streams)
{
    if (patches.isEmpty()) return;
    // Every span addresses the original bytes. Applying from right to left
    // keeps all remaining offsets valid, even for strings of different lengths.
    std::sort(patches.begin(), patches.end(), [](const auto &a, const auto &b) { return a.offset > b.offset; });
    qint64 size = m_raw.size();
    for (const auto &p : std::as_const(patches))
        size += p.after.size() - p.before.size();
    if (size > MaxDocument)
        throw Error("Edited scene exceeds document limit");
    auto candidate = m_raw;
    for (const auto &p : std::as_const(patches))
        candidate.replace(p.offset, p.before.size(), p.after);
    if (json::at(json::object(candidate, SceneFile), path) != expected)
        throw Error("Ambiguous or non-round-trippable JSON property");
    const int i = path.first() == "objects" ? (path.size()==1 ? -2 : path[1].toInt()) : -1;
    std::optional<pkg::Archive::Tail> tail;
    if (files) tail.emplace(m_archive->prepareAppend(*files, size,streams));
    m_history.push(new Edit(*this, std::move(patches), structural ? -3 : i, label, std::move(tail)));
}

void Document::appendLayer(const QJsonObject &object, const QMap<QString, QByteArray> &files,
                           const pkg::FilePayloads &streams)
{
    const auto id = integerId(object.value("id"));
    if (m_order.contains(id)) throw Error("Duplicate object ID: " + QString::number(id));
    // An appended node can only reference an existing parent. This also
    // excludes self-parenting and cycles before touching the undo stack.
    if (object.contains("parent")) order(integerId(object.value("parent")));
    auto patch = json::appendObject(m_raw, {"objects"}, object);
    commit({"objects", QString::number(m_nodes.size())}, object, {patch},
           "Add layer " + QString::number(id), &files,false,streams);
}

void Document::appendAsset(const QString &target,const QByteArray &bytes)
{
    if (bytes.isEmpty()) throw Error("Empty assets are not supported");
    auto tail=m_archive->prepareAppend({{target,bytes}},m_raw.size());
    m_history.push(new Edit(*this,{},-3,"Restore "+target,std::move(tail)));
}

void Document::appendEffect(qint64 id, const QJsonObject &effect, const QMap<QString, QByteArray> &files)
{
    const int i = order(id);
    if (locked(id)) throw Error("Layer is locked");
    const auto effects = layer(i).value("effects");
    if (!effects.isUndefined() && !effects.isArray()) throw Error("Expected an effects array");
    const QStringList path{"objects", QString::number(i)};
    auto patch = effects.isUndefined()
        ? json::insertMembers(m_raw, path, {{"effects", QJsonArray{effect}}})
        : json::appendObject(m_raw, path + QStringList{"effects"}, effect);
    commit(path + QStringList{"effects", QString::number(effects.toArray().size())}, effect, {patch},
           "Add effect to layer " + QString::number(id), &files);
}

void Document::editComponent(qint64 id, const QString &key, const QJsonValue &value,
                             const QMap<QString, QByteArray> &files)
{
    if (locked(id)) throw Error("Layer is locked");
    if (key != "effects" && key != "instanceoverride" && key != "origin")
        throw Error("Unsupported component field");
    const int i = order(id);
    const auto existing = layer(i).value(key);
    if (existing == value) {
        // Reimporting a missing file can restore a content-addressed
        // reference without changing a single byte of the scene.
        if (files.isEmpty()) return;
        auto tail=m_archive->prepareAppend(files,m_raw.size());
        m_history.push(new Edit(*this,{},-3,"Restore component assets",std::move(tail)));
        return;
    }
    const QStringList base{"objects", QString::number(i)};
    const auto path = base + QStringList{key};
    auto patch = existing.isUndefined() ? json::insertMembers(m_raw, base, {{key, value}})
                                         : json::replacement(m_raw, path, value);
    commit(path, value, {patch}, "Edit " + key, files.isEmpty() ? nullptr : &files, true);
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

void Document::setLayerProperties(qint64 id, const QJsonObject &fields)
{
    setLayerGroup({{id,fields}});
}

void Document::setLayerGroup(const QMap<qint64,QJsonObject> &changes)
{
    applyFields(changes,false,{},{});
}

void Document::design(qint64 id,const QJsonObject &fields,const QMap<QString,QByteArray> &files,
                      const pkg::FilePayloads &streams)
{
    applyFields({{id,fields}},true,files,streams);
}

void Document::applyFields(const QMap<qint64,QJsonObject> &changes,bool designEdit,
                           const QMap<QString,QByteArray> &files,const pkg::FilePayloads &streams)
{
    if (changes.isEmpty()) throw Error("Select a layer first");
    auto objects = m_scene.value("objects").toArray();
    QList<json::Patch> patches;
    for (auto entry = changes.cbegin(); entry != changes.cend(); ++entry) {
        const auto id = entry.key();
        if (locked(id)) throw Error("Layer is locked");
        const auto &fields = entry.value();
        if (fields.isEmpty())
            throw Error("Expected at least one layer property");
        const int i = order(id);
        const QStringList layerPath{"objects", QString::number(i)};
        auto expected = layer(i);
        QJsonObject added;
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            const auto key = it.key();
            const auto value = it.value();
            const auto property = expected.value(key);
            auto wrapper = property.toObject();
            const auto old = property.isObject() ? wrapper.value("value") : property;
            if (!scalar(value) || (!property.isUndefined() && value.type() != old.type()))
                throw Error("Invalid layer property type: " + key);
            if (key == "origin" || key == "scale" || key == "angles") {
                checkVector(key, "0 0 0", value);
            } else if (key == "visible") {
                if (!value.isBool()) throw Error("Expected boolean visibility");
            } else if (key == "alpha") {
                if (!value.isDouble() || value.toDouble() < 0 || value.toDouble() > 1)
                    throw Error("Expected opacity in [0, 1]");
            } else if (key=="colorBlendMode") {
                if (!blend::surface(expected)) throw Error("Select an image or text layer");
                if (!blend::supported(value.toInt(-1))) throw Error("Unknown layer blend mode");
                if (!blend::supported(blend::mode(expected))) throw Error("Cannot rewrite an unknown layer blend mode");
                if (property.isUndefined() && value.toInt()==0) continue;
            } else if (designEdit && expected.value("camera")=="default" && (key=="path" || key=="queuemode")) {
                if (property.isObject() || !value.isString()) throw Error("Bound camera resource");
                if (key=="path") {
                    const auto file=value.toString();
                    pkg::checkRelativePaths({file});
                    if (!file.startsWith("scripts/") || !file.endsWith(".json"))
                        throw Error("Expected an indexed script resource");
                } else if (value!="random" && value!="sequential") throw Error("Unknown path queue");
            } else if ((key=="zoom" || key=="fov") && expected.value("camera")=="default") {
                if (!value.isDouble() || (key=="zoom" ? value.toDouble()<0.01 || value.toDouble()>100 :
                                          value.toDouble()<1 || value.toDouble()>179))
                    throw Error("Invalid camera setting");
            } else if (key == "text") {
                if (!old.isString() || !value.isString()) throw Error("Expected an existing text layer");
            } else if (designEdit) {
                static const QSet<QString> keys{
                    "name","image","size","color","brightness","copybackground","font","pointsize",
                    "spacing","padding","verticalalign","horizontalalign","limitrows","maxrows",
                    "limitwidth","maxwidth","limituseellipsis","opaquebackground","backgroundcolor",
                    "backgroundbrightness"};
                if (!keys.contains(key)) throw Error("Unsupported style property: "+key);
                if (key=="size" || key=="spacing" || (key=="padding" && !value.isDouble()))
                    checkVector("size","0 0",value);
                if (key=="color" || key=="backgroundcolor") checkVector("color","0 0 0",value);
            } else {
                throw Error("Unsupported layer property: " + key);
            }
            if (old == value) continue;
            if (property.isUndefined()) {
                added.insert(key, value);
                expected.insert(key, value);
                continue;
            }
            auto path = layerPath;
            path.append(key);
            if (property.isObject()) {
                path.append("value");
                wrapper.insert("value", value);
                expected.insert(key, wrapper);
            } else {
                expected.insert(key, value);
            }
            patches.append(json::replacement(m_raw, path, value));
        }
        if (!added.isEmpty())
            patches.append(json::insertMembers(m_raw, layerPath, added));
        objects.replace(i,expected);
    }
    if (changes.size()==1) {
        const auto id = changes.firstKey();
        const int i = order(id);
        commit({"objects",QString::number(i)},objects.at(i),std::move(patches),"Edit layer " + QString::number(id),
               files.isEmpty() && streams.isEmpty() ? nullptr : &files,designEdit,streams);
    } else {
        // Validate every member against the same original bytes before
        // pushing a single undo command. No partial edits on failure.
        commit({"objects"},objects,std::move(patches),"Move layers");
    }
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
    if (requiresProject()) throw Error("Project properties need project.json. Use project_export instead of scene_save");
    m_archive->saveWithEntry(SceneFile, m_raw, newPackage);
    m_history.setClean();
}

void Document::protectSource(const QString &inputDirectory)
{
    if (!m_inputDirectory.isEmpty() || inputDirectory.isEmpty() || m_newTitle.isEmpty())
        throw Error("Cannot change the source directory");
    m_inputDirectory=inputDirectory;
}

QJsonObject Document::exportProject(const QString &newDirectory, const QString &format,
                                    const QString &title, const QByteArray &previewPng)
{
    return publish(newDirectory,format,title,previewPng,m_raw);
}

void Document::exportObservation(const QTemporaryDir &scratch,qint64 id,const QString &pointer,
                                 const QString &source,const QJsonArray &extra)
{
    if (!scratch.isValid() || extra.isEmpty() || extra.size()>96 || source.isEmpty())
        throw Error("Invalid native observation project");
    const auto path=resolve(id,pointer)+QStringList{"script"};
    if (!json::at(m_scene,path).isString()) throw Error("Observation target is not an attached script");
    const auto script=json::replacement(m_raw,path,source);
    const auto layers=json::appendObjects(m_raw,{"objects"},extra);
    if (script.offset+script.before.size()>layers.offset ||
        m_raw.size()+layers.after.size()+script.after.size()-script.before.size()>MaxDocument)
        throw Error("Observation exceeds scene limits");
    QByteArray copy=m_raw;
    copy.insert(layers.offset,layers.after);
    copy.replace(script.offset,script.before.size(),script.after);
    const auto check=json::object(copy,SceneFile);
    if (json::at(check,path)!=source || check.value("objects").toArray().size()!=m_nodes.size()+extra.size())
        throw Error("Cannot prepare observation copy");
    publish(scratch.filePath("project"),"packed","WPE SceneScript",{},copy);
}


void Document::exportTimeline(const QTemporaryDir &scratch,const QJsonArray &steps,qint64 id,
                              const QString &pointer,const QString &label,const QJsonObject &controls,
                              const QJsonArray &markers)
{
    if (!scratch.isValid() || markers.isEmpty() || markers.size()>8 || label.isEmpty() || controls.size()!=2)
        throw pkg::Error("Invalid timeline project");
    QJsonArray objects;
    auto edits=timelinePatches(steps,objects);
    std::sort(edits.begin(),edits.end(),[](const auto &a,const auto &b){return a.offset>b.offset;});
    auto copy=m_raw;
    qint64 size=copy.size();
    for (const auto &span : std::as_const(edits)) {
        size+=span.after.size()-span.before.size();
        if (size>MaxDocument) throw pkg::Error("Timeline draft is too large");
        copy.replace(span.offset,span.before.size(),span.after);
    }
    const auto scene=json::object(copy,SceneFile);
    if (scene.value("objects")!=objects) throw pkg::Error("Ambiguous or unsafe animation property");
    auto path=resolve(id,pointer)+QStringList{"animation","options"};
    auto options=json::at(scene,path).toObject();
    if (options.isEmpty()) throw pkg::Error("Missing native animation options");
    // Leave existing labels in place for scripts. Give an unnamed track a
    // private label in this temporary snapshot only.
    if (options.value("name").toString().isEmpty()) options.insert("name",label);
    else if (options.value("name")!=label) throw pkg::Error("Animation changed before preview");
    // Bind the preview cursor from frame zero, before autoplay can advance
    // the selected root. Leave the document and all other tracks untouched.
    options.insert("startpaused",true);
    const auto clock=json::replacement(copy,path,options);
    copy.replace(clock.offset,clock.before.size(),clock.after);
    const auto tail=json::appendObjects(copy,{"objects"},markers);
    copy.insert(tail.offset,tail.after);
    const auto verified=json::object(copy,SceneFile);
    if (copy.size()>MaxDocument || json::at(verified,path)!=options ||
        verified.value("objects").toArray().size()!=objects.size()+markers.size())
        throw pkg::Error("Timeline project validation failed");
    publish(scratch.filePath("project"),"packed","WPE Timeline",{},copy,controls);
}

QJsonObject Document::publish(const QString &newDirectory,const QString &format,const QString &title,
                              const QByteArray &previewPng,const QByteArray &sceneBytes,
                              const QJsonObject &temporaryControls)
{
    if (format != "packed" && format != "loose") throw Error("Expected packed or loose project");
    const auto fallback = m_newTitle.isEmpty() ? QFileInfo(newDirectory).fileName() : m_newTitle;
    const auto name = projectTitle(title.isEmpty() ? fallback : title);

    QJsonObject metadata{{"type", "scene"}, {"file", SceneFile}, {"title", name}, {"general", QJsonObject{}}};
    if (m_project) {
        for (auto key : {"general", "version", "contentrating", "ratingsex", "ratingviolence", "tags"})
            if (m_project->contains(key)) metadata.insert(key, m_project->value(key));
    }
    // The native player expects a control map even when the scene has no
    // controls. This also covers reopening a standalone PKG without metadata.
    if (!metadata.value("general").isObject()) throw Error("Expected a project general object");
    auto general = metadata.value("general").toObject();
    if (!general.contains("properties")) general.insert("properties", QJsonObject{});
    if (!general.value("properties").isObject()) throw Error("Expected a project properties object");
    if (!temporaryControls.isEmpty()) {
        auto properties=general.value("properties").toObject();
        for (auto i=temporaryControls.constBegin();i!=temporaryControls.constEnd();++i) {
            if (properties.contains(i.key())) throw Error("Preview control name collision");
            properties.insert(i.key(),i.value());
        }
        general.insert("properties",properties);
    }
    if (!general.value("supportsaudioprocessing").toBool() && sceneBytes.contains("registerAudioBuffers") &&
        declaresAudio(m_scene)) general.insert("supportsaudioprocessing",true);
    // Recover audio metadata when opening scene.pkg without its descriptor.
    if (!general.value("supportsaudioprocessing").toBool() && audio::needsAudio(*this))
        general.insert("supportsaudioprocessing",true);
    // Derive this from the actual TEX index, including a reopened standalone
    // package. Existing video control flags and unknown bits survive.
    if (!general.value("supportsvideo").toBool()) {
        for (const auto &entry : m_archive->entries()) {
            if (!entry.path.endsWith(".tex",Qt::CaseInsensitive) || entry.size<87) continue;
            const auto header=m_archive->readRange(entry.path,0,26);
            if (header.startsWith(QByteArray("TEXV0005\0TEXI0001\0",18)) && (header[22]&32)) {
                general.insert("supportsvideo",true);
                general.insert("supportsvideoflags",general.value("supportsvideoflags").toInt()|1);
                break;
            }
        }
    }
    metadata.insert("general", general);
    const bool preview = !previewPng.isEmpty(), packed = format == "packed";
    if (preview) metadata.insert("preview", "preview.png");
    const auto bytes = QJsonDocument(metadata).toJson(QJsonDocument::Compact);
    if (bytes.size() > MaxDocument) throw Error("Exported project metadata too large");
    m_archive->publishProject(newDirectory, m_inputDirectory, packed, bytes, sceneBytes, previewPng);
    return {{"format", format}, {"title", name}, {"files", m_archive->entries().size()},
            {"preview", preview}, {"project", "project.json"}, {"entry", packed ? "scene.pkg" : "scene.json"}};
}
} // namespace wpe::scene
