// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/document.h"
#include <QImage>

namespace wpe {
// Private playback data for a single selected property or combined group.
// A matching in-band receipt must be seen and cleared before returning pixels.
class TimelineSeek final {
public:
    TimelineSeek(const scene::Document &doc,const QJsonObject &request);
    void publish(scene::Document &doc,const QTemporaryDir &scratch) const;
    bool matches(const QJsonObject &request) const;
    QJsonObject requestFrame(const QJsonObject &request);
    QJsonObject hideReceipt() const;
    int receiptMask(const QImage &image) const;
    QSize size() const;
    QJsonObject description() const;
private:
    void setPosition(const QJsonObject &request);
    QRgb tag() const;
    int count=1,sourceWidth=0,sourceHeight=0,length=0;
    double position=0,requested=0;
    qint64 id=0;
    QString path,root,name,key;
    QJsonArray draft,markers;
    QJsonObject controls;
    QRgb left=0,right=0;
};
} // namespace wpe
