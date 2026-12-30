// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "pkg/archive.h"
#include <QCache>
#include <QImage>
#include <QJsonObject>

namespace wpe::texture {

struct Page {
    QSize size;
    int levels;
    qint64 offset, stored, expanded;
    bool compressed;
};

struct Frame {
    int page;
    QRect rect;
    float duration;
};

struct Info {
    QString entry, layout, codec;
    int format, flags;
    QSize storage, content;
    QList<Page> pages;
    QList<Frame> frames;
    QSize size() const { return frames.isEmpty() ? content : frames.first().rect.size(); }
    QJsonObject json() const;
};

// One cache per open package. Only native-resolution, straight RGBA images
// are cached; scene transforms and document edits are applied at draw time.
class Store {
public:
    explicit Store(pkg::Archive &archive);
    QJsonArray list() const;
    Info info(const QString &entry);
    QImage image(const QString &entry, int frame = 0, int timeMs = 0);
    void setLimit(int mib);
    void clear();
    QJsonObject status() const;

private:
    pkg::Archive &m_archive;
    QCache<QString, Info> m_headers{4 * 1024 * 1024};
    QCache<QString, QImage> m_pixels{128 * 1024 * 1024};
    qint64 m_hits = 0, m_misses = 0, m_evictions = 0, m_bypassed = 0;
};

QImage decodeBlocks(int format, const QByteArray &data, QSize page, QRect rect);
inline constexpr qint64 MaxMovie=1024LL*1024*1024;
QSize inspectMovie(const QString &localSnapshot);
QImage movieFrame(const QString &localSnapshot,QSize size,int timeMs);
// Use a private destination inside a fresh temporary directory. Audio track
// -2 keeps all streams, -1 drops audio, otherwise select by stream ordinal.
void exportMovie(const QString &localSnapshot,const QString &output,int start,int end,
                 int audioTrack,bool encode,const std::function<bool(int)> &progress);
QImage videoFrame(pkg::Archive &archive,const QString &entry,const Page &page,int timeMs);
QImage videoFrame(const QByteArray &mp4, QSize size, int timeMs);
} // namespace wpe::texture
