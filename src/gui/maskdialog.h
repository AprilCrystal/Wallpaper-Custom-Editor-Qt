// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/mask.h"
#include "theme.h"

namespace wpe::gui {
bool paintMask(QWidget *parent, MaskDraft &draft, const Theme &theme, const QString &title);
} // namespace wpe::gui
