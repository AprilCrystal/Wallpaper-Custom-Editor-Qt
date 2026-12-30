// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/typography.h"
#include <functional>

class QWidget;
namespace wpe::gui {
using SampleReady=std::function<void(scene::TextSample,const QString &)>;
using SampleRequest=std::function<void(const QJsonObject &,SampleReady)>;
std::optional<QJsonObject> layerDialog(QWidget *parent,const QString &kind,const QJsonObject &initial,
                                       const QJsonArray &fonts,QSize canvas,const SampleRequest &sample);
} // namespace wpe::gui
