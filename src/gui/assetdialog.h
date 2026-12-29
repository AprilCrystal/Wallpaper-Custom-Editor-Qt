// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QJsonObject>

class QWidget;

namespace wpe::gui {
QString showAssets(QWidget *parent, const QJsonObject &report, const QString &root);
} // namespace wpe::gui
