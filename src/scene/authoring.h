// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"

namespace wpe::scene {
QJsonObject blankScene(int width, int height, const QString &background);
QByteArray maskTexture(const QString &path);
qint64 nextObjectId(const Document &doc);
QJsonObject importImage(Document &doc, const QString &path, const QString &name = {});
} // namespace wpe::scene
