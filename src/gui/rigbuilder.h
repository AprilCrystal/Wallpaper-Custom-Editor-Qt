// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/rigbuild.h"
#include "theme.h"
#include <optional>

namespace wpe::gui {
struct GridSetup {
    QJsonObject recipe;
    QJsonArray steps;
};
std::optional<GridSetup> setupRig(QWidget *parent,const scene::rig::Source &source,
                                  const QString &layer,const Theme &theme);
} // namespace wpe::gui
