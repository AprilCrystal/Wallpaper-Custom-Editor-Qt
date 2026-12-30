// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/layout.h"
#include <QWidget>
#include <functional>

namespace wpe::gui {
// Pick from a snapshot of the click, including lower layers. No scene mutation.
void showPickMenu(QWidget *owner, QPoint global, const Layout &layout, const HitList &hits,
                  scene::ObjectId current, std::function<void(LivePick)> chosen);
} // namespace wpe::gui
