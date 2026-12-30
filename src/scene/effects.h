// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "document.h"

namespace wpe::scene {
// The installed fluid effect contains a trailing comma. Only allow this
// extension for effect definitions, never for scenes or custom edits.
QJsonObject effectDefinition(const QByteArray &bytes, const QString &label);
QJsonArray effectRoutes(const QJsonObject &definition, bool history);

// Inspect the selected library without running the shaders or importing files.
QJsonArray effectTemplates(const QString &root);
QJsonObject addEffect(Document &doc, qint64 id, const QString &root, const QString &name,
                      const QJsonObject &parameters = {});
} // namespace wpe::scene
