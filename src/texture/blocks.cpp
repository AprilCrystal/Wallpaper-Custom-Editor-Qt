// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "texture.h"
#include <QtEndian>
#include <array>
#include <cstring>

namespace wpe::texture {
namespace {
using Pixel = std::array<uchar, 4>;

Pixel rgb565(unsigned word)
{
    const unsigned r = word >> 11, g = (word >> 5) & 63, b = word & 31;
    return {uchar((r << 3) | (r >> 2)), uchar((g << 2) | (g >> 4)),
            uchar((b << 3) | (b >> 2)), 255};
}

void expand(const uchar *src, int format, Pixel *out)
{
    const auto *rgb = src + (format == 7 ? 0 : 8);
    const auto a = qFromLittleEndian<quint16>(rgb);
    const auto b = qFromLittleEndian<quint16>(rgb + 2);
    Pixel colors[4] = {rgb565(a), rgb565(b), {}, {}};
    for (int k = 0; k < 4; ++k) {
        const int x = colors[0][k], y = colors[1][k];
        if (format == 7 && a <= b) {
            colors[2][k] = (x + y) / 2;
        } else {
            colors[2][k] = (2 * x + y) / 3;
            colors[3][k] = (x + 2 * y) / 3;
        }
    }
    const auto indices = qFromLittleEndian<quint32>(rgb + 4);
    for (int i = 0; i < 16; ++i)
        out[i] = colors[(indices >> (2 * i)) & 3];
    if (format == 7)
        return;
    const auto bits = qFromLittleEndian<quint64>(src);
    if (format == 6) { // BC2 explicit alpha
        for (int i = 0; i < 16; ++i)
            out[i][3] = ((bits >> (4 * i)) & 15) * 17;
    } else { // BC3 interpolated alpha
        uchar alpha[8] = {src[0], src[1], 0, 0, 0, 0, 0, 255};
        const int n = alpha[0] > alpha[1] ? 7 : 5;
        for (int i = 1; i < n; ++i)
            alpha[i + 1] = ((n - i) * alpha[0] + i * alpha[1]) / n;
        for (int i = 0; i < 16; ++i)
            out[i][3] = alpha[(bits >> (16 + 3 * i)) & 7];
    }
}
} // namespace

QImage decodeBlocks(int format, const QByteArray &data, QSize page, QRect rect)
{
    const int stride = format == 7 ? 8 : 16;
    const auto columns = (page.width() + 3LL) / 4;
    if ((format != 4 && format != 6 && format != 7) || rect.isEmpty() ||
        !QRect(QPoint(), page).contains(rect) ||
        data.size() != columns * ((page.height() + 3LL) / 4) * stride)
        throw pkg::Error("Invalid BC texture extent");
    QImage image(rect.size(), QImage::Format_RGBA8888);
    if (image.isNull()) throw pkg::Error("Cannot allocate texture");
    // A frame can begin in the middle of a 4x4 block. Expand only the
    // intersecting blocks, even when the sheet is much larger than the frame.
    for (int y = rect.top() & ~3; y <= rect.bottom(); y += 4) {
        const int first = qMax(rect.top(), y), last = qMin(rect.bottom(), y + 3);
        for (int x = rect.left() & ~3; x <= rect.right(); x += 4) {
            const auto offset = ((y / 4) * columns + x / 4) * stride;
            Pixel pixels[16];
            expand(reinterpret_cast<const uchar *>(data.constData() + offset), format, pixels);
            const int left = qMax(x, rect.left()), right = qMin(x + 3, rect.right());
            for (int row = first; row <= last; ++row) {
                auto *dst = image.scanLine(row - rect.top()) + (left - rect.left()) * 4;
                std::memcpy(dst, pixels + (row - y) * 4 + left - x, (right - left + 1) * 4);
            }
        }
    }
    return image;
}
} // namespace wpe::texture
