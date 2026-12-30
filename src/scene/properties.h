// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>

namespace wpe::scene {
// Descriptor controls are distinct from a layer's stored (possibly bound)
// fallback. Changing a default never writes the layer's value or source code.
QString controlLabel(const QString &key, const QJsonObject &spec);
bool editableControl(const QJsonObject &spec);
bool liveControl(const QString &key, const QJsonObject &spec);
QJsonObject controlIndex(const QJsonObject &controls);
QJsonObject changedControls(const QJsonObject &controls, const QJsonObject &values);
QJsonObject liveDelta(const QJsonObject &before, const QJsonObject &after);
} // namespace wpe::scene
