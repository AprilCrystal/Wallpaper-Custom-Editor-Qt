// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "scene/document.h"
#include <QImage>

namespace wpe {
// WGC reads only the private preview. The desktop, engine files and active
// document (including undo history and script inputs) are never data channels.
class ScriptProbe {
public:
    ScriptProbe(const scene::Document &doc,const QJsonObject &request);
    QSize size() const;
    void publish(scene::Document &doc,const QTemporaryDir &scratch) const;
    QJsonObject decode(const QImage &frame) const;
    QJsonObject summary;
    int samples = 8, interval = 80;

private:
    qint64 id;
    QString path,source;
    QStringList watches;
    int width,height;
    quint32 signature;
    QJsonArray markers;
    QByteArray waiting;
};
} // namespace wpe
