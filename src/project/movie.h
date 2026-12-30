// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/media.h"
#include <QImage>
#include <functional>

namespace wpe::project {
// All offsets are in the presentation time of the immutable source. The
// right edge is exclusive. A selected audio track is zero based.
struct Range {
    static constexpr int All=-2, Silent=-1;
    int inMs=0,outMs=0,audioTrack=All;
    bool operator==(Range b) const { return inMs==b.inMs && outMs==b.outMs && audioTrack==b.audioTrack; }
};

struct Movie {
    using Progress=std::function<bool(int)>; // return false to cancel an encode
    VideoInput input;
    QByteArray digest;
    int durationMs=0,videoTracks=0,audioTracks=0,otherTracks=0;
    qint64 samples=0;
    using Ptr=std::shared_ptr<const Movie>;
    static Ptr read(const QString &path);
    Range full() const { return {0,durationMs,Range::All}; }
    void validate(Range range) const;
    QJsonObject info() const;
    QImage frame(int timeMs, int *seekMs=nullptr) const;
    Ptr cut(Range range,const Progress &progress={}) const;
    void validateOutput(const Movie &output,Range range) const;
    // Pins are retained by the owner, never dereference a QTemporaryFile
    // from the backup writer thread.
    std::function<void(QIODevice &)> writer() const;
    void write(QIODevice &out) const;
};
} // namespace wpe::project
