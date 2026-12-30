// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>
#include <optional>
class QWidget;

namespace wpe::gui {
std::optional<QJsonObject> propertyDialog(QWidget *owner,const QJsonObject &controls,bool playing);
}
