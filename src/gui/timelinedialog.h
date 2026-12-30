// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include "preview/layout.h"
#include "preview/preview.h"
#include <functional>

namespace wpe::gui {
struct TimelineHost {
    using Done=std::function<void(const Preview &,const QString &)>;
    // An empty request closes the private preview. The main playback window
    // is not a timeline session and must never be closed by this callback.
    std::function<void(const QJsonObject &,Done)> request;
    std::function<void()> cancel;
    QString unavailable;
};
std::optional<QJsonArray> editTimeline(QWidget *parent,const QJsonObject &scene,
    const Layout &layout,scene::ObjectId chosen,const Theme &theme,const TimelineHost &host);
} // namespace wpe::gui
