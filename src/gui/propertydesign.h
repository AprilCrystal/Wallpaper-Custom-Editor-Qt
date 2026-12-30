// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <optional>
class QWidget;

namespace wpe::gui {
std::optional<QJsonArray> designProperties(QWidget *owner,const QJsonObject &controls,const QJsonObject &scene);
std::optional<QJsonObject> bindProperty(QWidget *owner,const QJsonObject &controls,const QJsonObject &layer);
} // namespace wpe::gui
