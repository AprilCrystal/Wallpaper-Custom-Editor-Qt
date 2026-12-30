// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include <QJsonObject>
#include <optional>

namespace wpe::gui {
std::optional<QJsonObject> editProgram(QWidget *parent,const QJsonObject &state,
                                       const Theme &theme,bool live);
} // namespace wpe::gui
