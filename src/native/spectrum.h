// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "scene/document.h"
#include <QImage>

namespace wpe {
// Isolated, generated scene. No script, layer or asset from the open project
// can affect a sample. The only data source is the engine's AudioBuffers.
class SpectrumProbe final {
public:
    explicit SpectrumProbe(const QJsonObject &request);
    QJsonObject decode(const QImage &image) const;
    const int bands, count, interval;
    const quint32 signature;
    scene::Document document;
    static constexpr int Columns=16;
    static constexpr QSize size() { return {640,360}; }
};
} // namespace wpe
