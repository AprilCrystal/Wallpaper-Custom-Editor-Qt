// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"
#include <QImage>

namespace wpe::scene {
QJsonObject blankScene(int width, int height, const QString &background);
QByteArray imageTexture(const QString &path);
QByteArray maskTexture(const QImage &pixels);
// Native template images tile by default. Two-channel normal maps store R,G.
QByteArray effectTexture(const QImage &pixels, bool normalMap);
ObjectId availableObjectId(const Document &doc);
qint64 nextObjectId(const Document &doc);
QJsonObject importImage(Document &doc, const QString &path, const QString &name = {}, ObjectId replace = {});
struct VisualPaths { QString stem, model, material, texture; };
VisualPaths visualPaths(Document &doc, const QString &prefix, qint64 id);
QString replacementTarget(Document &doc, qint64 id);
void assignVisual(Document &doc, ObjectId replace, const QJsonObject &layer,
                  const QMap<QString,QByteArray> &files, const pkg::FilePayloads &streams = {});
} // namespace wpe::scene
