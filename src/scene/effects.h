// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "document.h"

namespace wpe::scene {
// Inspect the selected library without running the shaders or importing files.
QJsonArray effectTemplates(const QString &root);
QJsonObject addEffect(Document &doc, qint64 id, const QString &root, const QString &name,
                      const QJsonObject &parameters = {});
} // namespace wpe::scene
