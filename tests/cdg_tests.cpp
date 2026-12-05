#include "cdg.h"

#include <QtTest>

#include <limits>

namespace {

// One 24-byte CD+G packet: command, instruction, 2 parity bytes, 16 data
// bytes, 4 parity bytes. The decoder does not check parity.
QByteArray makePacket(int instruction, const QByteArray &payload = {}, int command = 9)
{
    QByteArray p(24, '\0');
    p[0] = static_cast<char>(command);
    p[1] = static_cast<char>(instruction);
    for (int i = 0; i < payload.size() && i < 16; ++i)
        p[4 + i] = payload.at(i);
    return p;
}

QByteArray bytes(std::initializer_list<int> values)
{
    QByteArray b;
    for (int v : values)
        b.append(static_cast<char>(v));
    return b;
}

QByteArray memoryPreset(int color) { return makePacket(1, bytes({color})); }

// The 6x12 tile: payload is c0, c1, row, column, then 12 row bitmaps.
QByteArray tilePayload(int c0, int c1, int row, int col, const QByteArray &rows)
{
    return bytes({c0, c1, row, col}) + rows;
}

QByteArray tilePacket(int c0, int c1, int row, int col, const QByteArray &rows, bool xorMode = false)
{
    return makePacket(xorMode ? 38 : 6, tilePayload(c0, c1, row, col, rows));
}

QByteArray solidRows(int bits) { return QByteArray(12, static_cast<char>(bits)); }

QByteArray scrollPacket(int instruction, int color, int h, int v)
{
    return makePacket(instruction, bytes({color, h, v}));
}

// A colour table with entry k = (hi[k], lo[k]).
QByteArray colorPacket(int instruction, const QList<QPair<int, int>> &entries)
{
    QByteArray payload;
    for (const auto &e : entries)
        payload += bytes({e.first, e.second});
    return makePacket(instruction, payload);
}

QByteArray idle(int count) { return QByteArray(count * 24, '\0'); }

QVector<quint8> snapshot(const CdgDecoder &d)
{
    QVector<quint8> out;
    for (int y = 0; y < CdgDecoder::Height; ++y)
        for (int x = 0; x < CdgDecoder::Width; ++x)
            out.append(static_cast<quint8>(d.pixel(x, y)));
    return out;
}

} // namespace

class CdgTests : public QObject {
    Q_OBJECT

private slots:
    void emptyInputIsEmpty();
    void paletteLowAndHigh();
    void memoryPresetClearsToColor();
    void tileDrawsAtRowAndColumn();
    void tileOutsideScreenIsIgnored();
    void xorTileCombinesWithScreen();
    void scrollPresetFillsRevealedEdge();
    void scrollCopyWraps();
    void scrollWithoutMovementDoesNothing();
    void advanceStopsAtRightTime();
    void goingBackStartsOver();
    void trailingPartialInstructionIsIgnored();
    void imageIsRgb32AndClearsDirty();
    void unknownInstructionsAreIgnored();
};

void CdgTests::emptyInputIsEmpty()
{
    CdgDecoder none;
    QVERIFY(none.isEmpty());
    CdgDecoder empty{QByteArray()};
    QVERIFY(empty.isEmpty());
    empty.advance(5.0);
    QVERIFY(empty.isEmpty());
    QCOMPARE(empty.pixel(0, 0), 0);
    QCOMPARE(empty.color(0), qRgb(0, 0, 0));
    const QImage img = empty.image();
    QCOMPARE(img.size(), QSize(300, 216));
    QCOMPARE(img.pixel(150, 100), qRgb(0, 0, 0));

    CdgDecoder tiny{QByteArray(23, '\x09')};
    QVERIFY(tiny.isEmpty());
    tiny.advance(1.0);

    CdgDecoder one{memoryPreset(1)};
    QVERIFY(!one.isEmpty());
}

void CdgTests::paletteLowAndHigh()
{
    // entry = (hi, lo); r = hi>>2, g = (hi&3)<<2 | lo>>4, b = lo&15, each x17.
    QList<QPair<int, int>> low(8, qMakePair(0, 0));
    low[0] = qMakePair(60, 0);   // r=15 g=0  b=0
    low[1] = qMakePair(14, 37);  // r=3  g=10 b=5
    low[7] = qMakePair(63, 63);  // r=15 g=15 b=15
    low[3] = qMakePair(0xC0 | 60, 0xC0 | 0); // bits above the low 6 are ignored
    QList<QPair<int, int>> high(8, qMakePair(0, 0));
    high[0] = qMakePair(0, 15);  // blue
    high[7] = qMakePair(4, 16);  // r=1 g=1 b=0

    CdgDecoder d(colorPacket(30, low) + colorPacket(31, high));
    QVERIFY(d.dirty());
    d.advance(1.0 / 300 * 0.5);
    QCOMPARE(d.color(0), qRgb(0, 0, 0)); // nothing consumed yet
    d.advance(1.0 / 300 * 1.5);
    QCOMPARE(d.color(0), qRgb(255, 0, 0));
    QCOMPARE(d.color(1), qRgb(51, 170, 85));
    QCOMPARE(d.color(2), qRgb(0, 0, 0));
    QCOMPARE(d.color(3), qRgb(255, 0, 0));
    QCOMPARE(d.color(7), qRgb(255, 255, 255));
    QCOMPARE(d.color(8), qRgb(0, 0, 0)); // high table not read yet
    d.advance(1.0);
    QCOMPARE(d.color(8), qRgb(0, 0, 255));
    QCOMPARE(d.color(15), qRgb(17, 17, 0));
    QCOMPARE(d.color(0), qRgb(255, 0, 0)); // low table untouched
    QCOMPARE(d.color(8 + 16), qRgb(0, 0, 255)); // index wraps to 0..15 via & 15 (=8)

    // The image uses the palette.
    CdgDecoder p(colorPacket(30, low) + memoryPreset(1));
    p.advance(1.0);
    QCOMPARE(p.image().pixel(10, 10), qRgb(51, 170, 85));
}

void CdgTests::memoryPresetClearsToColor()
{
    QList<QPair<int, int>> low(8, qMakePair(0, 0));
    low[5] = qMakePair(60, 0);
    CdgDecoder d(colorPacket(30, low) + memoryPreset(5) + memoryPreset(0x1F));
    d.advance(2.5 / 300);
    QCOMPARE(d.pixel(0, 0), 5);
    QCOMPARE(d.pixel(299, 215), 5);
    QCOMPARE(d.pixel(123, 77), 5);
    const QImage img = d.image();
    QCOMPARE(img.pixel(0, 0), qRgb(255, 0, 0));
    QCOMPARE(img.pixel(299, 215), qRgb(255, 0, 0));
    d.advance(3.5 / 300);
    QCOMPARE(d.pixel(0, 0), 15); // colour is masked to 4 bits
    QCOMPARE(d.pixel(299, 215), 15);
    QVERIFY(d.dirty());
}

void CdgTests::tileDrawsAtRowAndColumn()
{
    // Row r of the tile is 0b101010 for even rows and 0b010101 for odd rows.
    QByteArray rows;
    for (int r = 0; r < 12; ++r)
        rows.append(static_cast<char>(r % 2 ? 0b010101 : 0b101010));
    // Background 5 first, so we see the tile overwrite it, not blend with it.
    CdgDecoder d(memoryPreset(5) + tilePacket(1, 2, 2, 3, rows));
    d.advance(2.5 / 300);
    const int x0 = 3 * 6, y0 = 2 * 12;
    for (int r = 0; r < 12; ++r) {
        for (int c = 0; c < 6; ++c) {
            const bool set = (r % 2 == 0) ? (c % 2 == 0) : (c % 2 == 1);
            QCOMPARE(d.pixel(x0 + c, y0 + r), set ? 2 : 1);
        }
    }
    // Neighbours stay untouched.
    QCOMPARE(d.pixel(x0 - 1, y0), 5);
    QCOMPARE(d.pixel(x0 + 6, y0), 5);
    QCOMPARE(d.pixel(x0, y0 - 1), 5);
    QCOMPARE(d.pixel(x0, y0 + 12), 5);

    // The far bottom-right tile (row 17, column 49) is valid.
    CdgDecoder corner(tilePacket(0, 9, 17, 49, solidRows(63)));
    corner.advance(1.0);
    QCOMPARE(corner.pixel(299, 215), 9);
    QCOMPARE(corner.pixel(294, 204), 9);
    QCOMPARE(corner.pixel(293, 204), 0);

    // Row/column are masked to 5 / 6 bits: row 32+2 behaves like row 2.
    CdgDecoder masked(tilePacket(0, 4, 32 + 2, 64 + 3, solidRows(0x40 | 63)));
    masked.advance(1.0);
    QCOMPARE(masked.pixel(x0, y0), 4);
}

void CdgTests::tileOutsideScreenIsIgnored()
{
    CdgDecoder d(memoryPreset(5)
                 + tilePacket(1, 2, 0, 50, solidRows(63))   // x0 = 300
                 + tilePacket(1, 2, 18, 0, solidRows(63))   // y0 = 216
                 + tilePacket(1, 2, 31, 63, solidRows(63))); // far away
    d.advance(1.5 / 300); // only the preset
    (void)d.image();
    QVERIFY(!d.dirty());
    d.advance(1.0); // the three off-screen tiles
    QVERIFY(!d.dirty()); // they drew nothing, so nothing to redraw
    for (int y = 0; y < CdgDecoder::Height; ++y)
        for (int x = 0; x < CdgDecoder::Width; ++x)
            QVERIFY2(d.pixel(x, y) == 5, "pixel changed by an off-screen tile");
}

void CdgTests::xorTileCombinesWithScreen()
{
    // Screen 5; xor tile with c0=3 (bit 0) and c1=6 (bit 1), left half set.
    const QByteArray rows = solidRows(0b111000);
    CdgDecoder d(memoryPreset(5) + tilePacket(3, 6, 1, 1, rows, true)
                 + tilePacket(3, 6, 1, 1, rows, true));
    d.advance(2.5 / 300);
    const int x0 = 6, y0 = 12;
    for (int r = 0; r < 12; ++r) {
        for (int c = 0; c < 6; ++c)
            QCOMPARE(d.pixel(x0 + c, y0 + r), c < 3 ? (5 ^ 6) : (5 ^ 3));
    }
    QCOMPARE(d.pixel(x0 - 1, y0), 5);
    // Applying the same xor tile again restores the screen.
    d.advance(3.5 / 300);
    for (int r = 0; r < 12; ++r)
        for (int c = 0; c < 6; ++c)
            QCOMPARE(d.pixel(x0 + c, y0 + r), 5);
}

void CdgTests::scrollPresetFillsRevealedEdge()
{
    // A 6x12 block of colour 7 at the top-left, scrolled in each direction.
    const QByteArray setup = memoryPreset(0) + tilePacket(0, 7, 0, 0, solidRows(63));

    // Right by 6 (h index 1): block moves right, left strip gets the preset colour.
    CdgDecoder right(setup + scrollPacket(20, 9, 0x10, 0));
    right.advance(1.0);
    QCOMPARE(right.pixel(0, 0), 9);
    QCOMPARE(right.pixel(5, 11), 9);
    QCOMPARE(right.pixel(6, 0), 7);
    QCOMPARE(right.pixel(11, 11), 7);
    QCOMPARE(right.pixel(12, 0), 0);
    QCOMPARE(right.pixel(0, 12), 9); // the whole strip, not just the block rows
    QCOMPARE(right.pixel(299, 215), 0);

    // Down by 12 (v index 1): top strip is filled, block moves down a tile.
    CdgDecoder down(setup + scrollPacket(20, 9, 0, 0x10));
    down.advance(1.0);
    QCOMPARE(down.pixel(0, 0), 9);
    QCOMPARE(down.pixel(299, 11), 9);
    QCOMPARE(down.pixel(0, 12), 7);
    QCOMPARE(down.pixel(5, 23), 7);
    QCOMPARE(down.pixel(0, 24), 0);

    // Left by 6 (h index 2): the block is shifted out, right strip filled.
    CdgDecoder left(setup + scrollPacket(20, 9, 0x20, 0));
    left.advance(1.0);
    QCOMPARE(left.pixel(0, 0), 0);
    QCOMPARE(left.pixel(294, 0), 9);
    QCOMPARE(left.pixel(299, 215), 9);
    QCOMPARE(left.pixel(293, 0), 0);

    // Up by 12 (v index 2): bottom strip filled.
    CdgDecoder up(setup + scrollPacket(20, 9, 0, 0x20));
    up.advance(1.0);
    QCOMPARE(up.pixel(0, 0), 0);
    QCOMPARE(up.pixel(0, 204), 9);
    QCOMPARE(up.pixel(299, 215), 9);
    QCOMPARE(up.pixel(0, 203), 0);
}

void CdgTests::scrollCopyWraps()
{
    const QByteArray setup = memoryPreset(0) + tilePacket(0, 7, 0, 0, solidRows(63));

    // Left by 6 with copy: the block re-appears at the right edge.
    CdgDecoder left(setup + scrollPacket(24, 9, 0x20, 0));
    left.advance(1.0);
    QCOMPARE(left.pixel(0, 0), 0);
    QCOMPARE(left.pixel(294, 0), 7);
    QCOMPARE(left.pixel(299, 11), 7);
    QCOMPARE(left.pixel(294, 12), 0);

    // Up by 12 with copy: the block re-appears at the bottom.
    CdgDecoder up(setup + scrollPacket(24, 9, 0, 0x20));
    up.advance(1.0);
    QCOMPARE(up.pixel(0, 0), 0);
    QCOMPARE(up.pixel(0, 204), 7);
    QCOMPARE(up.pixel(5, 215), 7);
    QCOMPARE(up.pixel(6, 204), 0);

    // Both axes at once wrap diagonally (right + down from the bottom-right).
    CdgDecoder diag(memoryPreset(0) + tilePacket(0, 7, 17, 49, solidRows(63))
                    + scrollPacket(24, 9, 0x10, 0x10));
    diag.advance(1.0);
    QCOMPARE(diag.pixel(0, 0), 7);
    QCOMPARE(diag.pixel(5, 11), 7);
    QCOMPARE(diag.pixel(6, 0), 0);
    QCOMPARE(diag.pixel(299, 215), 0);
}

void CdgTests::scrollWithoutMovementDoesNothing()
{
    // h/v index 0 and 3 mean no scroll; low bits are the unused fine offset.
    CdgDecoder d(memoryPreset(4) + scrollPacket(20, 9, 0x05, 0x0F)
                 + scrollPacket(24, 9, 0x30, 0x30));
    d.advance(1.5 / 300);
    (void)d.image();
    QVERIFY(!d.dirty());
    d.advance(3.0 / 300);
    QVERIFY(!d.dirty());
    QCOMPARE(d.pixel(0, 0), 4);
    QCOMPARE(d.pixel(299, 215), 4);
}

void CdgTests::advanceStopsAtRightTime()
{
    // Packet 0 paints 1, packet 299 paints 2, packet 300 paints 3.
    QByteArray data = memoryPreset(1) + idle(298) + memoryPreset(2) + memoryPreset(3);
    QCOMPARE(data.size(), 301 * 24);
    CdgDecoder d(data);

    d.advance(0.0);
    QCOMPARE(d.pixel(0, 0), 0);
    d.advance(-3.0);
    QCOMPARE(d.pixel(0, 0), 0);
    d.advance(0.5 / 300);
    QCOMPARE(d.pixel(0, 0), 0); // not even one whole packet has elapsed
    d.advance(1.5 / 300);
    QCOMPARE(d.pixel(0, 0), 1);
    d.advance(0.5);
    QCOMPARE(d.pixel(0, 0), 1);
    d.advance(299.5 / 300);
    QCOMPARE(d.pixel(0, 0), 1); // packet 299 is not due yet
    d.advance(1.0);
    QCOMPARE(d.pixel(0, 0), 2);
    QCOMPARE(d.pixel(299, 215), 2);
    d.advance(300.5 / 300);
    QCOMPARE(d.pixel(0, 0), 2);
    d.advance(301.5 / 300);
    QCOMPARE(d.pixel(0, 0), 3);
    d.advance(1e9); // far past the end
    QCOMPARE(d.pixel(0, 0), 3);
    d.advance(std::numeric_limits<double>::infinity());
    QCOMPARE(d.pixel(0, 0), 3);
}

void CdgTests::goingBackStartsOver()
{
    QList<QPair<int, int>> low(8, qMakePair(0, 0));
    low[1] = qMakePair(60, 0);
    // 0: preset 1, 10: xor tile, 20: palette, 30: preset 2.
    QByteArray data = memoryPreset(1) + idle(9) + tilePacket(0, 3, 0, 0, solidRows(63), true)
        + idle(9) + colorPacket(30, low) + idle(9) + memoryPreset(2);

    CdgDecoder d(data);
    d.advance(15.5 / 300); // preset + xor tile applied
    QCOMPARE(d.pixel(0, 0), 1 ^ 3);
    QCOMPARE(d.pixel(6, 0), 1);
    QCOMPARE(d.color(1), qRgb(0, 0, 0));
    const QVector<quint8> early = snapshot(d);

    d.advance(35.0 / 300);
    QCOMPARE(d.pixel(0, 0), 2);
    QCOMPARE(d.color(1), qRgb(255, 0, 0));
    (void)d.image();
    QVERIFY(!d.dirty());

    // Back in time: replay, the xor tile must not be applied twice and the
    // palette loaded later must be forgotten.
    d.advance(15.5 / 300);
    QVERIFY(d.dirty());
    QCOMPARE(d.color(1), qRgb(0, 0, 0));
    QCOMPARE(snapshot(d), early);

    // Back to the very start: blank screen, black palette.
    d.advance(0.0);
    QCOMPARE(d.pixel(0, 0), 0);
    QCOMPARE(d.pixel(6, 0), 0);
    // And forward again reaches the same end state.
    d.advance(100.0);
    QCOMPARE(d.pixel(0, 0), 2);
    QCOMPARE(d.color(1), qRgb(255, 0, 0));
}

void CdgTests::trailingPartialInstructionIsIgnored()
{
    // A complete preset, then 23 bytes of what would be another preset.
    QByteArray data = memoryPreset(1) + memoryPreset(2).left(23);
    CdgDecoder d(data);
    QVERIFY(!d.isEmpty());
    d.advance(100.0);
    QCOMPARE(d.pixel(0, 0), 1);
    QCOMPARE(d.pixel(299, 215), 1);

    // A few stray bytes after a whole packet, and a partial palette packet.
    QList<QPair<int, int>> low(8, qMakePair(60, 0));
    CdgDecoder e(memoryPreset(1) + QByteArray(5, '\x09') + colorPacket(30, low).left(10));
    e.advance(100.0);
    QCOMPARE(e.pixel(0, 0), 1);
    QCOMPARE(e.color(0), qRgb(0, 0, 0));

    // Seeking back and forth stays safe too.
    e.advance(0.0);
    e.advance(100.0);
    QCOMPARE(e.pixel(0, 0), 1);
}

void CdgTests::imageIsRgb32AndClearsDirty()
{
    CdgDecoder d(memoryPreset(0));
    QVERIFY(d.dirty()); // a fresh decoder has something to show
    QImage img = d.image();
    QCOMPARE(img.format(), QImage::Format_RGB32);
    QCOMPARE(img.width(), 300);
    QCOMPARE(img.height(), 216);
    QVERIFY(!d.dirty());

    d.advance(0.0);
    QVERIFY(!d.dirty()); // nothing drawn, nothing to redraw
    d.advance(1.0);
    QVERIFY(d.dirty());
    QImage again = d.image();
    QVERIFY(!d.dirty());
    QCOMPARE(again.format(), QImage::Format_RGB32);
    QCOMPARE(again.size(), QSize(300, 216));
    // Without changes image() still returns a full picture.
    QCOMPARE(d.image(), again);
}

void CdgTests::unknownInstructionsAreIgnored()
{
    QByteArray data = memoryPreset(3)
        + makePacket(1, bytes({7}), 8)       // not a CD+G command (command != 9)
        + makePacket(1, bytes({7}), 0)       // idle packet
        + makePacket(2, bytes({7}))          // border preset, not handled
        + makePacket(28, bytes({7}))         // transparent colour, not handled
        + makePacket(0x2A, bytes({7}));      // unknown
    CdgDecoder d(data);
    d.advance(1.0);
    QCOMPARE(d.pixel(0, 0), 3);
    QCOMPARE(d.pixel(299, 215), 3);

    // The command byte only counts its low 6 bits.
    CdgDecoder masked(makePacket(1, bytes({6}), 0x40 | 9));
    masked.advance(1.0);
    QCOMPARE(masked.pixel(10, 10), 6);
}

QTEST_MAIN(CdgTests)
#include "cdg_tests.moc"
