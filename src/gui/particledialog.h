// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <optional>

class QWidget;
namespace wpe::gui {
std::optional<QJsonArray> editParticles(QWidget *parent,const QString &name,const QJsonObject &snapshot);
} // namespace wpe::gui
