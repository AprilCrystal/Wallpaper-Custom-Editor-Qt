// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/layout.h"
class QWidget;
namespace wpe::gui {
std::optional<QJsonObject> editScript(QWidget *owner,const Layout &layout,
    const QJsonObject &projectControls,scene::ObjectId selected,const QString &installation,bool playing,bool dark);
} // namespace wpe::gui
