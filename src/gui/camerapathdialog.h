// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
class QWidget;
namespace wpe::gui {
QJsonArray editCameraPaths(QWidget *parent,const QJsonObject &snapshot);
} // namespace wpe::gui
