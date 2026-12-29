// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "document.h"

namespace wpe::scene {
namespace {
bool enginePath(const QString &path)
{
    return path.startsWith("models/util/") || path.startsWith("materials/util/")
        || path.startsWith("materials/particle/") || path.startsWith("shaders/generic");
}

QString fileValue(QJsonValue value)
{
    return value.isObject() ? value.toObject().value("value").toString() : value.toString();
}

// Resolve names strictly against the archive. A reference is never a host path.
// Visit shared resources once while retaining every incoming reference.
class Graph {
public:
    explicit Graph(pkg::Archive &archive) : archive(archive)
    {
        for (const auto &entry : archive.entries())
            paths.insert(entry.path);
    }

    void addLayer(qint64 id, const QJsonObject &layer)
    {
        owner = id;
        for (const auto &kind : {"image", "model", "font", "particle"})
            add(kind, fileValue(layer.value(kind)));
        for (const auto &sound : layer.value("sound").toArray())
            add("sound", fileValue(sound));
        for (const auto &fx : layer.value("effects").toArray())
            add("effect", fx.toObject().value("file").toString());
    }

    QJsonObject resolve()
    {
        owner.reset();
        for (qsizetype i = 0; i < queue.size(); ++i) {
            source = queue.at(i);
            QJsonObject object;
            try {
                object = json::object(archive.readEntry(source, 16 * 1024 * 1024), source);
            } catch (const pkg::Error &e) {
                issues.append(QJsonObject{{"path", source}, {"message", QString::fromUtf8(e.what())}});
                continue;
            }
            add("material", object.value("material").toString());
            add("puppet", object.value("puppet").toString());
            for (const auto &child : object.value("children").toArray())
                add("childParticle", child.toObject().value("name").toString());
            for (const auto &pass : object.value("passes").toArray()) {
                const auto p = pass.toObject();
                add("passMaterial", p.value("material").toString());
                const QString shader = p.value("shader").toString();
                if (!shader.isEmpty()) {
                    add("vertexShader", "shaders/" + shader + ".vert");
                    add("fragmentShader", "shaders/" + shader + ".frag");
                }
                for (const auto &tex : p.value("textures").toArray()) {
                    const auto name = fileValue(tex);
                    if (!name.isEmpty())
                        add("texture", "materials/" + name + ".tex");
                }
            }
            for (const auto &dep : object.value("dependencies").toArray())
                add("dependency", dep.toString());
        }
        return {{"edges", edges}, {"issues", issues}, {"counts", counts}};
    }

private:
    void add(const QString &kind, const QString &target)
    {
        if (target.isEmpty())
            return;
        if (edges.size() >= 100000)
            throw pkg::Error("Too many resource references");
        const bool local = paths.contains(target);
        const QString status = local ? "local" : enginePath(target) ? "external" : "unresolved";
        QJsonObject edge{{"from", source}, {"to", target}, {"kind", kind}, {"status", status}};
        if (owner)
            edge.insert("id", *owner);
        edges.append(edge);
        counts.insert(status, counts.value(status).toInt() + 1);
        if (local && target.endsWith(".json", Qt::CaseInsensitive) && !seen.contains(target)) {
            seen.insert(target);
            queue.append(target);
        }
    }

    pkg::Archive &archive;
    QSet<QString> paths;
    QSet<QString> seen{"scene.json"};
    QStringList queue;
    QString source = "scene.json";
    ObjectId owner;
    QJsonArray edges, issues;
    QJsonObject counts;
};
} // namespace

QJsonObject Document::resources(ObjectId id) const
{
    Graph graph(*m_archive);
    if (id)
        graph.addLayer(*id, layer(order(*id)));
    else
        for (int i = 0; i < m_nodes.size(); ++i)
            graph.addLayer(m_nodes[i].id, layer(i));
    return graph.resolve();
}
} // namespace wpe::scene
