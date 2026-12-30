// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/layout.h"
#include <functional>

class QWidget;
namespace wpe::gui {
struct WatchHost {
    using Reply=std::function<void(const QJsonObject &)>;
    QString player;
    std::function<void(const QJsonObject &,Reply,Reply)> start;
    std::function<void()> cancel;
};
int watchScript(QWidget *parent,const QJsonObject &property,const QJsonObject &controls,
                int cursorLine,const WatchHost &host);
std::optional<QJsonObject> editScript(QWidget *owner,const Layout &layout,
    const QJsonObject &projectControls,scene::ObjectId selected,const QString &installation,bool playing,bool dark,
    const WatchHost &host);
} // namespace wpe::gui
