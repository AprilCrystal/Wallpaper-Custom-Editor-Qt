// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/document.h"
class QWidget;
namespace wpe::gui {
scene::ObjectId fontDialog(QWidget *parent,const QJsonObject &report,scene::ObjectId selected);
} // namespace wpe::gui
