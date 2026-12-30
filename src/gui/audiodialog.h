// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include "scene/document.h"
#include <functional>

namespace wpe::gui {
struct SpectrumHost {
    using Reply=std::function<void(const QJsonObject &)>;
    QString unavailable;
    std::function<void(const QJsonObject &,Reply,Reply)> start;
    std::function<void()> cancel;
};

std::optional<QJsonObject> editAudio(QWidget *parent,const QJsonObject &state,scene::ObjectId selected,
                                     const Theme &theme,const SpectrumHost &host);
} // namespace wpe::gui
