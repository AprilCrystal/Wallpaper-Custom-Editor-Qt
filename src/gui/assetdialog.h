// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QJsonObject>

class QWidget;

namespace wpe::gui {
struct AssetChoice { QString output,target,source; };
AssetChoice showAssets(QWidget *parent, const QJsonObject &report, const QString &root);
} // namespace wpe::gui
