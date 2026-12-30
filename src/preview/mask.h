// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview.h"

namespace wpe {
struct MaskBrush {
    double radius=32, strength=1, feather=.35, angle=0;
    bool erase=false;
};

// Owned by a single editor or tool session. No archive or worker references
// survive construction. Apply checks the target again on its document thread.
class MaskDraft {
public:
    MaskDraft(scene::Document &doc, Renderer &renderer, const QJsonObject &args);
    bool flow() const { return direction; }
    QSize size() const { return pixels.size(); }
    const QImage &image() const { return pixels; }
    const QImage &background() const { return base; }
    QImage overlay(QRect region) const;
    QJsonObject status() const;
    bool dirty() const { return initial!=pixels; }
    bool canUndo() const { return position>0; }
    bool canRedo() const { return position<history.size(); }
    void begin(MaskBrush brush);
    QRect segment(QPointF a, QPointF b);
    void finish();
    void cancel();
    void stroke(const MaskBrush &brush,const QList<QPointF> &points);
    void step(bool redo);
    bool apply(scene::Document &doc) const;
private:
    struct Change { QRect area; QImage before, after; };
    qint64 id;
    quint64 assetVersion;
    QJsonObject target, layer;
    QString texture;
    bool direction=false;
    QImage initial, pixels, base, before, coverage;
    MaskBrush pen;
    QRect bounds;
    QList<Change> history;
    int position=0;
    qint64 bytes=0;
};
} // namespace wpe
