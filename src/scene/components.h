// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"
#include <QImage>

namespace wpe::scene {
QJsonArray componentList(const QString &root);
QJsonObject addComponent(Document &doc, const QString &root, const QString &name);
QJsonObject particleParameters(const QJsonObject &layer);
void updateParticle(Document &doc, qint64 id, const QJsonObject &parameters);
bool followsCursor(const QJsonObject &layer);
void followCursor(Document &doc, qint64 id, bool enabled);

class AssetCatalog;
QJsonObject effectStack(const Document &doc, qint64 id,const AssetCatalog *library=nullptr);
void editEffects(Document &doc,qint64 id,const QJsonArray &steps);
void editEffect(Document &doc, qint64 id, const QString &op, const QJsonObject &args, const QImage &painted = {});
} // namespace wpe::scene
