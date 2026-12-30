// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "texture.h"
#include <QBuffer>
#include <QImageReader>
#include <QJsonArray>
#include <QtEndian>
#include <lz4.h>
#include <cmath>
#include <cstring>

namespace wpe::texture {
namespace {
constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 MaxBlock = 256 * MiB;
void check(bool ok, const QString &why)
{
    if (!ok) throw pkg::Error(why);
}

class Reader {
public:
    pkg::Archive &archive;
    const QString &entry;
    qint64 end, pos = 0;
    QByteArray take(qint64 n)
    {
        auto b = archive.readRange(entry, pos, n);
        pos += n;
        return b;
    }
    int number()
    {
        return qFromLittleEndian<qint32>(take(4).constData());
    }
    QSize dimensions()
    {
        const int w = number(), h = number();
        check(w > 0 && h > 0 && w <= 32768 && h <= 32768 && qint64(w) * h <= MaxBlock / 4,
              "Invalid or oversized TEX dimensions");
        return {w, h};
    }
    void sprites(Info &info)
    {
        check(take(9) == QByteArray("TEXS0003\0", 9), "Unsupported sprite header");
        const int count = number();
        const QSize frame = dimensions();
        check(count > 0 && count <= 65536 && end - pos == count * 32LL, "Invalid sprite count");
        const auto bytes = take(end - pos);
        for (int i = 0; i < count; ++i) {
            const auto *p = bytes.constData() + 32 * i;
            const int page = qFromLittleEndian<qint32>(p);
            const float duration = qFromLittleEndian<float>(p + 4);
            const float x = qFromLittleEndian<float>(p + 8), y = qFromLittleEndian<float>(p + 12);
            check(page >= 0 && page < info.pages.size() && std::isfinite(duration) && duration >= 0
                  && x >= 0 && x <= 32768 && y >= 0 && y <= 32768 && x == int(x) && y == int(y)
                  && qFromLittleEndian<float>(p + 16) == frame.width()
                  && qFromLittleEndian<float>(p + 20) == 0 && qFromLittleEndian<float>(p + 24) == 0
                  && qFromLittleEndian<float>(p + 28) == frame.height(), "Unsupported sprite coordinates");
            const QRect rect(QPoint(int(x), int(y)), frame);
            check(QRect(QPoint(), info.pages[page].size).contains(rect), "Sprite outside sheet");
            info.frames.append({page, rect, duration});
        }
    }
    Info parse()
    {
        Info info;
        info.entry = entry;
        check(take(18) == QByteArray("TEXV0005\0TEXI0001\0", 18), "Unsupported TEX header");
        info.format = number();
        info.flags = number();
        info.storage = dimensions();
        info.content = dimensions();
        number();
        const auto layout = take(9);
        check(layout == QByteArray("TEXB0003\0", 9) || layout == QByteArray("TEXB0004\0", 9),
              "Unsupported TEXB layout");
        info.layout = QString::fromLatin1(layout.constData(), 8);
        const int count = number(), kind = number();
        check(count > 0 && count <= 1024, "Invalid TEX page count");
        if (info.layout == "TEXB0004") number();
        if (info.flags & 32) info.codec = "MP4";
        else if (kind == 2) info.codec = "JPEG";
        else if (kind == 13) info.codec = "PNG";
        else if (kind == -1) {
            static const QHash<int, QString> formats{{0, "RGBA8"}, {4, "BC3"}, {6, "BC2"},
                                                      {7, "BC1"}, {8, "RG8"}, {9, "R8"}};
            info.codec = formats.value(info.format);
        }
        check(!info.codec.isEmpty(), "Unsupported TEX payload");
        for (int page = 0; page < count; ++page) {
            const int levels = number();
            check(levels > 0 && levels <= 32, "Invalid mip count");
            for (int level = 0; level < levels; ++level) {
                const auto size = dimensions();
                const int compression = number(), target = number(), stored = number();
                const int expanded = compression ? target : stored;
                const bool plainMovie=info.codec=="MP4" && !compression && levels==1 && count==1;
                const auto limit=plainMovie ? MaxMovie : MaxBlock;
                check((compression == 0 || compression == 1) && stored > 0 && stored <= limit
                      && stored <= end - pos && expanded > 0 && expanded <= limit,
                      "Invalid TEX mip range");
                if (level == 0) info.pages.append({size, levels, pos, stored, expanded, bool(compression)});
                pos += stored;
            }
        }
        if (info.flags & 4) sprites(info);
        else check(QRect(QPoint(), info.pages.first().size).contains(QRect(QPoint(), info.content)),
                   "TEX content exceeds mip size");
        check(pos == end, "Unexpected TEX trailing data");
        return info;
    }
};

QImage decode(pkg::Archive &archive, const Info &info, const Page &page, QRect rect, int timeMs)
{
    if (info.codec=="MP4" && !page.compressed) {
        const auto image=videoFrame(archive,info.entry,page,timeMs);
        return image.rect()==rect ? image : image.copy(rect);
    }
    auto data = archive.readRange(info.entry, page.offset, page.stored);
    if (page.compressed) {
        QByteArray raw(page.expanded, Qt::Uninitialized);
        check(LZ4_decompress_safe(data.constData(), raw.data(), data.size(), raw.size()) == raw.size(),
              "LZ4 size mismatch");
        data = std::move(raw);
    }
    if (info.codec == "MP4") {
        auto image = videoFrame(data, page.size, timeMs);
        return image.rect() == rect ? image : image.copy(rect);
    }
    if (info.codec == "PNG" || info.codec == "JPEG") {
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, info.codec.toLatin1().toLower());
        reader.setAutoDetectImageFormat(false);
        check(reader.size() == page.size, "Embedded image size mismatch");
        auto image = reader.read();
        check(!image.isNull() && image.size() == page.size, "Invalid embedded image: " + reader.errorString());
        if (image.rect() != rect) image = image.copy(rect);
        return std::move(image).convertToFormat(QImage::Format_RGBA8888);
    }
    if (info.format == 4 || info.format == 6 || info.format == 7)
        return decodeBlocks(info.format, data, page.size, rect);
    const int channels = info.format == 0 ? 4 : info.format == 8 ? 2 : 1;
    check(data.size() == qint64(page.size.width()) * page.size.height() * channels, "Raw TEX size mismatch");
    QImage image(rect.size(), QImage::Format_RGBA8888);
    check(!image.isNull(), "Cannot allocate texture");
    for (int y = 0; y < image.height(); ++y) {
        const auto *p = reinterpret_cast<const uchar *>(data.constData())
            + ((y + rect.y()) * page.size.width() + rect.x()) * channels;
        auto *out = image.scanLine(y);
        if (channels == 4) {
            std::memcpy(out, p, image.width() * 4);
            continue;
        }
        for (int x = 0; x < image.width(); ++x, p += channels, out += 4) {
            out[0] = p[0];
            out[1] = channels == 1 ? p[0] : p[1];
            out[2] = channels == 1 ? p[0] : 0;
            out[3] = 255;
        }
    }
    return image;
}
} // namespace

QJsonObject Info::json() const
{
    QJsonArray sheets;
    for (const auto &p : pages)
        sheets.append(QJsonObject{{"width", p.size.width()}, {"height", p.size.height()},
                                  {"levels", p.levels}, {"lz4", p.compressed}, {"bytes", p.stored}});
    return {{"entry", entry}, {"layout", layout}, {"format", format}, {"codec", codec}, {"flags", flags},
            {"storageWidth", storage.width()}, {"storageHeight", storage.height()},
            {"contentWidth", content.width()}, {"contentHeight", content.height()},
            {"width", size().width()}, {"height", size().height()},
            {"pages", sheets}, {"frames", frames.size()}};
}

Store::Store(pkg::Archive &archive) : m_archive(archive) {}

QJsonArray Store::list() const
{
    QJsonArray entries;
    for (const auto &e : m_archive.entries())
        if (e.path.endsWith(".tex", Qt::CaseInsensitive))
            entries.append(QJsonObject{{"entry", e.path}, {"bytes", qint64(e.size)}});
    return entries;
}

Info Store::info(const QString &entry)
{
    if (auto *cached = m_headers.object(entry)) return *cached;
    for (const auto &e : m_archive.entries()) {
        if (e.path == entry && entry.endsWith(".tex", Qt::CaseInsensitive)) {
            const auto parsed = Reader{m_archive, entry, e.size}.parse();
            const auto cost = sizeof(Info) + parsed.pages.size() * sizeof(Page)
                + parsed.frames.size() * sizeof(Frame) + entry.size() * 2;
            m_headers.insert(entry, new Info(parsed), cost);
            return parsed;
        }
    }
    throw pkg::Error("Missing TEX: " + entry);
}

QImage Store::image(const QString &entry, int frame, int timeMs)
{
    const auto desc = info(entry);
    check(frame >= 0 && (frame == 0 || frame < desc.frames.size()), "Invalid atlas frame");
    check(timeMs >= 0 && (timeMs == 0 || desc.codec == "MP4"), "Expected a video for timeMs");
    const auto key = QString::number(frame) + '/' + QString::number(timeMs) + '/' + entry;
    if (auto *cached = m_pixels.object(key)) {
        ++m_hits;
        return *cached;
    }
    ++m_misses;
    const auto part = desc.frames.isEmpty() ? Frame{0, QRect(QPoint(), desc.content), 0} : desc.frames[frame];
    auto pixels = decode(m_archive, desc, desc.pages[part.page], part.rect, timeMs);
    check(!pixels.isNull() && pixels.size() == part.rect.size(), "Decoded size mismatch");
    if (pixels.sizeInBytes() <= m_pixels.maxCost()) {
        const auto before = m_pixels.size();
        m_pixels.insert(key, new QImage(pixels), pixels.sizeInBytes());
        m_evictions += before + 1 - m_pixels.size();
    } else {
        ++m_bypassed;
    }
    return pixels;
}

void Store::setLimit(int mib)
{
    check(mib >= 0 && mib <= 2048, "Cache limit must be 0..2048 MiB");
    const auto before = m_pixels.size();
    m_pixels.setMaxCost(mib * MiB);
    m_evictions += before - m_pixels.size();
}

void Store::clear()
{
    m_headers.clear();
    m_pixels.clear();
}

QJsonObject Store::status() const
{
    return {{"limitBytes", m_pixels.maxCost()}, {"usedBytes", m_pixels.totalCost()},
            {"images", m_pixels.size()}, {"headers", m_headers.size()}, {"hits", m_hits},
            {"misses", m_misses}, {"evictions", m_evictions}, {"bypassed", m_bypassed}};
}
} // namespace wpe::texture
