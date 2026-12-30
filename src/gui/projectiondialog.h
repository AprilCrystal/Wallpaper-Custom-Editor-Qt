// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/preview.h"
class QWidget;
namespace wpe::gui {
std::optional<QJsonObject> showProjection(QWidget *parent,const Preview &preview);
}
