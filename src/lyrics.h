#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <functional>

// Lyric and MIDI parsing. Lyrics are always Lines: each line a list of tokens
// {start, end, text}. A token keeps its own spaces, so syllables glue together
// and words stay apart.
namespace Lyrics {

struct Token {
    double start = 0;
    double end = 0;
    QString text;
    bool operator==(const Token &o) const { return start == o.start && end == o.end && text == o.text; }
};
using Line = QList<Token>;
using Lines = QList<Line>;

// One token before line building: when it starts, its text, and whether a new
// line starts before it.
struct RawToken {
    double time = 0;
    QString text;
    bool breakBefore = false;
};

// ---------------------------------------------------------------- SMF
// status 0xFF is a meta event (meta = its type), 0xF0/0xF7 sysex, anything
// else a channel event whose data is its one or two data bytes.
struct MidiEvent {
    qint64 tick = 0;
    quint8 status = 0;
    quint8 meta = 0;
    QByteArray data;
};
using Track = QList<MidiEvent>;
struct Smf {
    int division = 0;
    QList<Track> tracks;
};

// Empty tracks and a reason in `error` for a file that isn't a MIDI file or
// uses SMPTE timing.
Smf readSmf(const QByteArray &data, QString *error = nullptr);
// Format 1. Events are written in tick order; same-tick events keep their order.
QByteArray writeSmf(int division, const QList<Track> &tracks);
bool isNote(const MidiEvent &e);
// changes: (tick, microseconds per quarter note) -> tick to seconds.
std::function<double(qint64)> makeTempo(int division, QList<QPair<qint64, int>> changes);
std::function<double(qint64)> smfTempo(const Smf &smf);
QString trackName(const Track &track);

// One entry per track: "melody", "chorus" or "base" (only tracks with notes
// are classified by name; the rest are "base").
QStringList midiGroups(const QList<Track> &tracks);
// group -> SMF bytes keeping every non-note event but only that group's notes.
// "base" always; "melody" and "chorus" only when some track is in the group.
QMap<QString, QByteArray> splitMidi(const Smf &smf, const QStringList &groups);

// ---------------------------------------------------------------- lines
Lines buildLines(const QList<RawToken> &tokens, double cap = 3.0);
// Standard lyric events (0x05), else KAR-style text events (0x01 after '@' headers).
Lines midiLyrics(const Smf &smf);
// Clone Hero / Rock Band "PART VOCALS" track.
Lines chorusMidLyrics(const Smf &smf);
Lines chartLyrics(const QString &text);
// song.ini: lowercased keys, trimmed values; comments and sections skipped.
QHash<QString, QString> parseIni(const QString &text);

// ---------------------------------------------------------------- LRC
// Sync offset in engine seconds (+ = lyrics later). The tag stores the opposite
// sign in milliseconds (LRC convention).
double lrcGetOffset(const QString &text);
bool lrcIsSuspect(const QString &text);
// "word" (enhanced <mm:ss.xx> stamps), "line" (plain [mm:ss.xx]) or "none".
QString lrcKind(const QString &text);
// Sets or removes the [offset:] tag and drops [kk:suspect]; every other byte
// (line endings included) is kept.
QString lrcSetOffset(const QString &text, double seconds);
// Plain and enhanced LRC; [offset:] is not applied. Line-timed lyrics are
// spread word by word over the time until the next line.
Lines parseLrc(const QString &text);

// ---------------------------------------------------------------- the stage
// Which two lines are on screen (page = index of the top one) and which one is
// being sung. Flips 1.5 s early, never while the bottom line is still sung.
struct Page {
    int now = 0;
    int page = 0;
};
Page pickPage(const Lines &lines, double t);
// Count-in dots (0-3) before the next line when it follows a break of 6 s or more.
int countInDots(const Lines &lines, double t);

// For QML: a list of {start, end, text}.
QVariantList toVariant(const Line &line);
QString lineText(const Line &line);

} // namespace Lyrics
