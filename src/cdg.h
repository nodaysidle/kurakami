#pragma once

#include <QByteArray>
#include <QImage>
#include <QVector>
#include <array>

// CD+G graphics: 300 packets a second of 24 bytes each, drawing a 300x216,
// 16-colour screen. advance() replays the packets up to a time; going back in
// time replays from the start.
class CdgDecoder {
public:
    static constexpr int Width = 300;
    static constexpr int Height = 216;

    explicit CdgDecoder(const QByteArray &data = {});
    void advance(double seconds);
    bool isEmpty() const { return m_packets == 0; }
    // True when the screen changed since the last image().
    bool dirty() const { return m_dirty; }
    QImage image();
    // The palette index at (x, y), for tests.
    int pixel(int x, int y) const { return m_pixels[y * Width + x]; }
    QRgb color(int index) const { return m_palette[index & 15]; }

private:
    void reset();
    void packet(int offset);
    void tile(int d, bool xorMode);
    void scroll(int color, int h, int v, bool copy);

    QByteArray m_data;
    int m_packets = 0;
    int m_next = 0;
    QVector<quint8> m_pixels;
    std::array<QRgb, 16> m_palette{};
    bool m_dirty = true;
};
