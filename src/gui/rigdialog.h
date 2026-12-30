// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "rigcanvas.h"
#include <optional>

namespace wpe::gui {
std::optional<QJsonArray> editRig(QWidget *parent,const scene::rig::Draft &draft,
                                  const QString &layer,const QImage &texture,const Theme &colors);
} // namespace wpe::gui
