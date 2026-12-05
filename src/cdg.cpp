#include "cdg.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr int PacketSize = 24;
constexpr int PacketsPerSecond = 300;
constexpr int TileWidth = 6;
constexpr int TileHeight = 12;

constexpr int CmdMemoryPreset = 1;
constexpr int CmdTileBlock = 6;
constexpr int CmdScrollPreset = 20;
constexpr int CmdScrollCopy = 24;
constexpr int CmdColorsLow = 30;
constexpr int CmdColorsHigh = 31;
constexpr int CmdTileBlockXor = 38;

inline int byteAt(const QByteArray &data, int index)
{
    return static_cast<quint8>(data.at(index));
}

inline QRgb black()
{
    return qRgb(0, 0, 0);
}

} // namespace

CdgDecoder::CdgDecoder(const QByteArray &data)
    : m_data(data)
    , m_packets(static_cast<int>(data.size() / PacketSize))
{
    reset();
}

void CdgDecoder::reset()
{
    m_next = 0;
    m_pixels = QVector<quint8>(Width * Height, 0);
    m_palette.fill(black());
    m_dirty = true;
}

void CdgDecoder::advance(double seconds)
{
    const double slot = std::floor(seconds * PacketsPerSecond);
    if (std::isnan(slot))
        return;
    const int target = static_cast<int>(std::clamp(slot, 0.0, static_cast<double>(m_packets)));
    if (target < m_next)
        reset(); // seek backwards: replay from the start
    while (m_next < target)
        packet(m_next++ * PacketSize);
}

void CdgDecoder::packet(int o)
{
    if ((byteAt(m_data, o) & 0x3f) != 9)
        return;
    const int d = o + 4;
    const int instruction = byteAt(m_data, o + 1) & 0x3f;
    switch (instruction) {
    case CmdMemoryPreset:
        std::fill(m_pixels.begin(), m_pixels.end(), static_cast<quint8>(byteAt(m_data, d) & 15));
        m_dirty = true;
        break;
    case CmdScrollPreset:
    case CmdScrollCopy:
        scroll(byteAt(m_data, d) & 15, byteAt(m_data, d + 1), byteAt(m_data, d + 2),
               instruction == CmdScrollCopy);
        break;
    case CmdTileBlock:
    case CmdTileBlockXor:
        tile(d, instruction == CmdTileBlockXor);
        break;
    case CmdColorsLow:
    case CmdColorsHigh: {
        const int base = instruction == CmdColorsLow ? 0 : 8;
        for (int k = 0; k < 8; ++k) {
            const int hi = byteAt(m_data, d + 2 * k) & 63;
            const int lo = byteAt(m_data, d + 2 * k + 1) & 63;
            const int r = ((hi >> 2) & 15) * 17;
            const int g = (((hi & 3) << 2) | ((lo >> 4) & 3)) * 17;
            const int b = (lo & 15) * 17;
            m_palette[base + k] = qRgb(r, g, b);
        }
        m_dirty = true;
        break;
    }
    default:
        break;
    }
}

void CdgDecoder::tile(int d, bool xorMode)
{
    const int c0 = byteAt(m_data, d) & 15;
    const int c1 = byteAt(m_data, d + 1) & 15;
    const int y0 = (byteAt(m_data, d + 2) & 31) * TileHeight;
    const int x0 = (byteAt(m_data, d + 3) & 63) * TileWidth;
    if (x0 > Width - TileWidth || y0 > Height - TileHeight)
        return;
    for (int r = 0; r < TileHeight; ++r) {
        const int bits = byteAt(m_data, d + 4 + r) & 63;
        for (int c = 0; c < TileWidth; ++c) {
            const int col = ((bits >> (5 - c)) & 1) ? c1 : c0;
            quint8 &px = m_pixels[(y0 + r) * Width + x0 + c];
            px = static_cast<quint8>(xorMode ? (px ^ col) : col);
        }
    }
    m_dirty = true;
}

void CdgDecoder::scroll(int color, int h, int v, bool copy)
{
    static const int dxTable[4] = {0, TileWidth, -TileWidth, 0};
    static const int dyTable[4] = {0, TileHeight, -TileHeight, 0};
    const int dx = dxTable[((h & 0x3f) >> 4) & 3];
    const int dy = dyTable[((v & 0x3f) >> 4) & 3];
    if (!dx && !dy)
        return;
    QVector<quint8> out(Width * Height);
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; ++x) {
            const int sx = x - dx;
            const int sy = y - dy;
            const bool inside = sx >= 0 && sx < Width && sy >= 0 && sy < Height;
            quint8 value;
            if (inside)
                value = m_pixels[sy * Width + sx];
            else if (copy)
                value = m_pixels[((sy + Height) % Height) * Width + ((sx + Width) % Width)];
            else
                value = static_cast<quint8>(color);
            out[y * Width + x] = value;
        }
    }
    m_pixels = out;
    m_dirty = true;
}

QImage CdgDecoder::image()
{
    QImage img(Width, Height, QImage::Format_RGB32);
    for (int y = 0; y < Height; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < Width; ++x)
            line[x] = m_palette[m_pixels[y * Width + x] & 15] | 0xff000000u;
    }
    m_dirty = false;
    return img;
}
