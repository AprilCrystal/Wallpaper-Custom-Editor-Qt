// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/document.h"
#include <QSize>

namespace wpe {
// Video projects retain their original media. Conversion creates a new Scene
// and makes the first import a normal undoable layer operation.
struct VideoInput {
    QString name;
    QString projectDirectory;
    QSize size;
    pkg::FilePayload payload;
    QJsonObject insert(scene::Document &doc,const QString &overrideName = {}, scene::ObjectId replace = {}) const;
    static VideoInput read(const QString &input);
};
QJsonObject replaceMedia(scene::Document &doc,qint64 id,const QString &source);
QJsonObject restoreAsset(scene::Document &doc,const QString &root,const QString &target,const QString &source);
struct OpenedDocument {
    std::unique_ptr<scene::Document> document;
    QJsonObject conversion;
};
OpenedDocument openEditable(const QString &source,const QString &project={});
} // namespace wpe
