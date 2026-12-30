// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "layout.h"

namespace wpe {
struct Projection {
    Layout layout;
    QJsonObject report;
};
// Evaluate only explicitly supported defaults on a copy. Never run JavaScript.
Projection projectDefaults(scene::Document &doc, const QString &assetRoot = {});
QJsonObject editCamera(scene::Document &doc, const QJsonObject &args);
} // namespace wpe
