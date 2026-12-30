// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "layout.h"

namespace wpe {
// Estimate an image's pose only from the current captured native frame.
// Insufficient or conflicting evidence leaves selection to other methods.
std::optional<LivePick> matchPose(const Layer &layer,QPointF click,const QImage &frame,
                                  const QTransform &toFrame,int &budget);
} // namespace wpe
