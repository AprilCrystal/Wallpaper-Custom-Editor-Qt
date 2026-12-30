// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "pkg/archive.h"
#include "jsonedit.h"

#include <QAbstractItemModel>
#include <QHash>
#include <QJsonArray>
#include <QSet>
#include <QTemporaryDir>
#include <QUndoStack>
#include <memory>
#include <optional>

namespace wpe::scene {
using ObjectId = std::optional<qint64>;

// Model indexes carry the original objects[] index, never a mutable display row.
// A missing ID selects the scene root instead of a particular layer.
class Document final : public QAbstractItemModel {
public:
    enum Role { IdRole = Qt::UserRole + 1, OrderRole, KindRole };
    explicit Document(const QString &source, const QString &project = {});
    Document(const QString &title, int width, int height, const QString &background);

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex & = {}) const override { return 1; }
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    QJsonObject status() const;
    QJsonObject tree() const;
    QJsonObject controls() const;
    void setControlValues(const QJsonObject &values);
    void editControls(const QJsonArray &steps);
    void bindProperty(qint64 id,const QString &pointer,const QJsonValue &user);
    void editScript(qint64 id,const QString &pointer,const QJsonValue &source,
                    const QJsonObject &inputs={},const QString &expectedHash={});
    bool editTimeline(const QJsonArray &steps);
    bool requiresProject() const { return controls()!=m_originalControls; }
    void markProjectSaved() { m_history.setClean(); }
    QJsonValue get(ObjectId id, const QString &pointer) const;
    QJsonArray bindings(ObjectId id = {}) const;
    QJsonObject resources(ObjectId id = {}) const;
    void set(ObjectId id, const QString &pointer, const QJsonValue &value);
    // One canvas gesture, including any properties omitted from the original layer.
    void setLayerProperties(qint64 id, const QJsonObject &fields);
    void setLayerGroup(const QMap<qint64,QJsonObject> &changes);
    // Validated authoring fields and any newly imported assets form one undo step.
    void design(qint64 id, const QJsonObject &fields, const QMap<QString,QByteArray> &files = {},
                const pkg::FilePayloads &streams = {});
    // Complete subtree operations are validated and recorded as a single edit.
    QList<qint64> arrange(const QList<qint64> &selection, const QString &operation, const QString &name = {});
    bool locked(qint64 id) const;
    void appendLayer(const QJsonObject &layer, const QMap<QString, QByteArray> &files,
                     const pkg::FilePayloads &streams = {});
    void appendAsset(const QString &target, const QByteArray &bytes);
    void appendEffect(qint64 id, const QJsonObject &effect, const QMap<QString, QByteArray> &files);
    void editComponent(qint64 id, const QString &key, const QJsonValue &value,
                       const QMap<QString, QByteArray> &files = {});
    // The reference, changed nested files and overrides share one undo record.
    void commitParticle(qint64 id, const QString &file, const QJsonValue &overrides,
                        const QMap<QString,QByteArray> &files);
    void commitRig(qint64 id,const QString &image,const QJsonArray &instances,
                   const QMap<QString,QByteArray> &files);
    // Revision invalidates structural caches on every apply, undo and redo.
    // Asset identity returns to its previous value on undo.
    // Includes scalar edits, project controls and navigation of the undo
    // stack. revision() is reserved for structural cache invalidation.
    quint64 editStamp() const { return m_editStamp; }
    quint64 revision() const { return m_revision; }
    quint64 assetVersion() const { return m_archive->assetVersion(); }
    void bind(ObjectId id, const QString &pointer, const QJsonValue &user);
    void undo();
    void redo();
    void save(const QString &newPackage);
    // Publish a separate project without changing this document's save point.
    QJsonObject exportProject(const QString &newDirectory, const QString &format,
                              const QString &title, const QByteArray &previewPng = {});
    // Private native observation projects can only be written inside a fresh
    // scratch directory. Normal export never receives temporary layer data.
    void exportObservation(const QTemporaryDir &scratch,qint64 id,const QString &pointer,
                           const QString &source,const QJsonArray &extra);
    void exportTimeline(const QTemporaryDir &scratch,const QJsonArray &steps,qint64 id,
                        const QString &pointer,const QString &label,const QJsonObject &controls,
                        const QJsonArray &markers);
    // Conversions create a fresh scene but must not publish inside the source.
    void protectSource(const QString &inputDirectory);
    bool dirty() const { return !m_history.isClean(); }
    pkg::Archive &assets() const { return *m_archive; }

private:
    friend class Recovery;
    QJsonObject publish(const QString &newDirectory,const QString &format,const QString &title,
                        const QByteArray &previewPng,const QByteArray &sceneBytes,
                        const QJsonObject &temporaryControls={});
    QList<json::Patch> timelinePatches(const QJsonArray &steps,QJsonArray &objects) const;
    struct Node {
        qint64 id;
        int parent = -1;
        int row = -1;
        QList<int> children;
    };
    class Edit;
    class ControlEdit;
    void commitControls(const QJsonObject &controls);
    void buildTree();
    int order(qint64 id) const;
    QJsonObject layer(int i) const;
    QModelIndex modelIndex(int i) const;
    QStringList resolve(ObjectId id, const QString &pointer, bool edit = false) const;
    void change(const QStringList &path, const QJsonValue &value, const QString &label);
    void applyFields(const QMap<qint64,QJsonObject> &changes, bool designEdit,
                     const QMap<QString,QByteArray> &files, const pkg::FilePayloads &streams);
    void commit(const QStringList &path, const QJsonValue &expected, QList<json::Patch> patches,
                const QString &label, const QMap<QString, QByteArray> *files = nullptr, bool structural = false,
                const pkg::FilePayloads &streams = {});
    void apply(const QList<json::Patch> &patches, bool forward, int layer,
               const std::optional<pkg::Archive::Tail> &tail);

    std::unique_ptr<QTemporaryDir> m_workspace;
    std::unique_ptr<pkg::Archive> m_archive;
    QString m_inputDirectory;
    QString m_newTitle;
    quint64 m_revision = 0, m_editStamp = 0;
    QByteArray m_raw;
    QJsonObject m_scene;
    std::optional<QJsonObject> m_project;
    QJsonObject m_originalControls;
    QList<Node> m_nodes;
    QHash<qint64, int> m_order;
    QList<int> m_roots;
    QUndoStack m_history;
};
} // namespace wpe::scene
