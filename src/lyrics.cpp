#include "lyrics.h"

#include <QRegularExpression>
#include <QStringDecoder>
#include <QVariantMap>
#include <algorithm>
#include <climits>
#include <cmath>

namespace Lyrics {

namespace {

// ---------------------------------------------------------------- text helpers

// Python's str.splitlines(): every line break Python knows, \r\n as one.
QStringList splitLines(const QString &text, bool keepEnds = false) {
    QStringList out;
    int start = 0;
    const int n = int(text.size());
    for (int i = 0; i < n; ++i) {
        const char16_t c = text.at(i).unicode();
        const bool brk = c == '\n' || c == '\r' || c == 0x0b || c == 0x0c || c == 0x1c || c == 0x1d
                         || c == 0x1e || c == 0x85 || c == 0x2028 || c == 0x2029;
        if (!brk)
            continue;
        int end = i + 1;
        if (c == '\r' && i + 1 < n && text.at(i + 1) == '\n')
            end = i + 2;
        out.append(text.mid(start, (keepEnds ? end : i) - start));
        start = end;
        i = end - 1;
    }
    if (start < n)
        out.append(text.mid(start));
    return out;
}

QString stripChars(QString s, const QString &chars, bool left, bool right) {
    int a = 0, b = int(s.size());
    while (left && a < b && chars.contains(s.at(a)))
        ++a;
    while (right && b > a && chars.contains(s.at(b - 1)))
        --b;
    return s.mid(a, b - a);
}

// Text bytes of a MIDI event: UTF-8, else Windows-1252 (what old KAR files use).
QString decode(const QByteArray &bytes) {
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = utf8(bytes);
    if (!utf8.hasError())
        return text;
    static const char16_t high[32] = {
        0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178};
    QString out;
    out.reserve(bytes.size());
    for (const char ch : bytes) {
        const auto b = quint8(ch);
        out.append(b >= 0x80 && b < 0xA0 ? QChar(high[b - 0x80]) : QChar(b));
    }
    return out;
}

// ---------------------------------------------------------------- SMF helpers

// A variable-length quantity at `i`; false when the data ends first.
bool vlq(const QByteArray &b, int &i, qint64 &n) {
    n = 0;
    for (int k = 0; k < 5; ++k) {
        if (i >= b.size())
            return false;
        const auto c = quint8(b[i++]);
        n = (n << 7) | (c & 0x7F);
        if (!(c & 0x80))
            return true;
    }
    return false;
}

QByteArray vlqBytes(qint64 n) {
    QByteArray out(1, char(n & 0x7F));
    n >>= 7;
    while (n) {
        out.prepend(char((n & 0x7F) | 0x80));
        n >>= 7;
    }
    return out;
}

Track readTrack(const QByteArray &b) {
    Track ev;
    int i = 0;
    qint64 t = 0;
    quint8 run = 0;
    while (i < b.size()) {
        qint64 d;
        if (!vlq(b, i, d) || i >= b.size())
            break;
        t += d;
        const auto s = quint8(b[i]);
        if (s == 0xFF) {
            if (i + 1 >= b.size())
                break;
            const auto mt = quint8(b[i + 1]);
            int j = i + 2;
            qint64 len;
            if (!vlq(b, j, len))
                break;
            ev.append({t, 0xFF, mt, b.mid(j, int(len))});
            i = j + int(len);
            if (mt == 0x2F)
                break;
        } else if (s == 0xF0 || s == 0xF7) {
            int j = i + 1;
            qint64 len;
            if (!vlq(b, j, len))
                break;
            ev.append({t, s, 0, b.mid(j, int(len))});
            i = j + int(len);
        } else {
            if (s & 0x80) {
                run = s;
                ++i;
            }
            if (!run) // data byte with no running status: not a MIDI track we can read
                break;
            const int n = ((run & 0xF0) == 0xC0 || (run & 0xF0) == 0xD0) ? 1 : 2;
            ev.append({t, run, 0, b.mid(i, n)});
            i += n;
        }
    }
    return ev;
}

quint32 be32(const QByteArray &b, int at) {
    return (quint32(quint8(b[at])) << 24) | (quint32(quint8(b[at + 1])) << 16) | (quint32(quint8(b[at + 2])) << 8)
           | quint32(quint8(b[at + 3]));
}
quint16 be16(const QByteArray &b, int at) { return quint16((quint8(b[at]) << 8) | quint8(b[at + 1])); }
void put32(QByteArray &out, quint32 v) {
    out.append(char(v >> 24)).append(char(v >> 16)).append(char(v >> 8)).append(char(v));
}
void put16(QByteArray &out, quint16 v) { out.append(char(v >> 8)).append(char(v)); }

QList<QPair<qint64, QString>> metaTexts(const Track &track, quint8 type) {
    QList<QPair<qint64, QString>> out;
    for (const auto &e : track)
        if (e.status == 0xFF && e.meta == type)
            out.append({e.tick, decode(e.data)});
    return out;
}

// ---------------------------------------------------------------- Chorus helpers

// Rock Band / Clone Hero lyric conventions: the text to show, or null to skip.
QString chToken(QString x) {
    x = x.trimmed();
    if (x.isEmpty() || x.startsWith('[') || x.startsWith('+'))
        return {};
    x = stripChars(x, "#^*%$", false, true);
    if (x.endsWith('='))
        return x.chopped(1) + "-";
    if (x.endsWith('-'))
        return x.chopped(1);
    return x + " ";
}

Lines chLines(const std::function<double(qint64)> &f, QList<QPair<qint64, QString>> lyr,
              const QList<qint64> &phraseStarts) {
    std::sort(lyr.begin(), lyr.end());
    QList<RawToken> toks;
    bool haveLast = false;
    qint64 last = 0;
    for (const auto &[t, raw] : lyr) {
        const QString x = chToken(raw);
        if (x.isNull())
            continue;
        qint64 p = LLONG_MIN; // no phrases: every token in one
        if (!phraseStarts.isEmpty())
            p = qint64(std::upper_bound(phraseStarts.begin(), phraseStarts.end(), t) - phraseStarts.begin()) - 1;
        toks.append({f(t), x, haveLast && p != last});
        last = p;
        haveLast = true;
    }
    return buildLines(toks);
}

// ---------------------------------------------------------------- LRC regexes

const QRegularExpression &tagRe() {
    static const QRegularExpression re("^\\s*\\[([A-Za-z]+):([^\\]]*)\\]\\s*$");
    return re;
}
const QRegularExpression &suspectRe() {
    static const QRegularExpression re("^\\s*\\[kk:\\s*suspect\\s*\\]\\s*$", QRegularExpression::CaseInsensitiveOption);
    return re;
}
const QRegularExpression &wordStamp() {
    static const QRegularExpression re("<\\d+:\\d+(?:\\.\\d+)?>");
    return re;
}
const QRegularExpression &lineStamp() {
    static const QRegularExpression re("\\[(\\d+):(\\d+(?:\\.\\d+)?)\\]");
    return re;
}

} // namespace

// ================================================================ SMF

Smf readSmf(const QByteArray &data, QString *error) {
    Smf smf;
    if (data.size() < 14 || !data.startsWith("MThd")) {
        if (error) *error = "not a MIDI file";
        return smf;
    }
    const int ntrk = be16(data, 10);
    const int div = be16(data, 12);
    if (div & 0x8000) {
        if (error) *error = "SMPTE-timed MIDI is not supported";
        return smf;
    }
    smf.division = div;
    qint64 pos = 8 + qint64(be32(data, 4));
    while (pos + 8 <= data.size() && smf.tracks.size() < ntrk) {
        const qint64 len = be32(data, int(pos + 4));
        if (data.mid(int(pos), 4) == "MTrk")
            smf.tracks.append(readTrack(data.mid(int(pos + 8), int(qMin<qint64>(len, data.size())))));
        pos += 8 + len;
    }
    return smf;
}

QByteArray writeSmf(int division, const QList<Track> &tracks) {
    QByteArray out("MThd");
    put32(out, 6);
    put16(out, 1);
    put16(out, quint16(tracks.size()));
    put16(out, quint16(division));
    for (Track ev : tracks) {
        std::stable_sort(ev.begin(), ev.end(), [](const MidiEvent &a, const MidiEvent &b) { return a.tick < b.tick; });
        QByteArray body;
        qint64 last = 0;
        for (const auto &e : ev) {
            body += vlqBytes(e.tick - last);
            last = e.tick;
            if (e.status == 0xFF) {
                body.append(char(0xFF)).append(char(e.meta));
                body += vlqBytes(e.data.size()) + e.data;
            } else if (e.status == 0xF0 || e.status == 0xF7) {
                body.append(char(e.status));
                body += vlqBytes(e.data.size()) + e.data;
            } else {
                body.append(char(e.status));
                body += e.data;
            }
        }
        out += "MTrk";
        put32(out, quint32(body.size()));
        out += body;
    }
    return out;
}

bool isNote(const MidiEvent &e) {
    return e.status < 0xF0 && ((e.status & 0xF0) == 0x80 || (e.status & 0xF0) == 0x90);
}

std::function<double(qint64)> makeTempo(int division, QList<QPair<qint64, int>> changes) {
    struct Point {
        qint64 tick;
        double seconds;
        int usec;
    };
    std::sort(changes.begin(), changes.end());
    QList<Point> pts{{0, 0.0, 500000}};
    const double div = division > 0 ? division : 1;
    for (const auto &[t, u] : changes) {
        const Point &p = pts.last();
        pts.append({t, p.seconds + double(t - p.tick) * p.usec / 1e6 / div, u});
    }
    return [pts, div](qint64 tick) {
        auto it = std::upper_bound(pts.begin(), pts.end(), tick, [](qint64 v, const Point &p) { return v < p.tick; });
        const Point &p = it == pts.begin() ? pts.first() : *(it - 1);
        return p.seconds + double(tick - p.tick) * p.usec / 1e6 / div;
    };
}

std::function<double(qint64)> smfTempo(const Smf &smf) {
    QList<QPair<qint64, int>> changes;
    for (const auto &track : smf.tracks)
        for (const auto &e : track)
            if (e.status == 0xFF && e.meta == 0x51 && !e.data.isEmpty()) {
                qint64 v = 0;
                for (const char c : e.data)
                    v = (v << 8) | quint8(c);
                changes.append({e.tick, int(v)});
            }
    return makeTempo(smf.division, changes);
}

QString trackName(const Track &track) {
    for (const auto &e : track)
        if (e.status == 0xFF && e.meta == 0x03)
            return decode(e.data).trimmed();
    return {};
}

QStringList midiGroups(const QList<Track> &tracks) {
    static const QRegularExpression melody("melod|vocal|voice|vox|singer|guide", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression chorus("chor|backing|backup|harm|bgv|bvox|choir", QRegularExpression::CaseInsensitiveOption);
    QStringList out;
    for (const auto &track : tracks) {
        const QString name = trackName(track);
        if (!std::any_of(track.begin(), track.end(), isNote))
            out.append("base");
        else if (chorus.match(name).hasMatch())
            out.append("chorus");
        else if (melody.match(name).hasMatch())
            out.append("melody");
        else
            out.append("base");
    }
    return out;
}

QMap<QString, QByteArray> splitMidi(const Smf &smf, const QStringList &groups) {
    QMap<QString, QByteArray> out;
    for (const QString g : {"base", "melody", "chorus"}) {
        if (g != "base" && !groups.contains(g))
            continue;
        QList<Track> tracks;
        for (int k = 0; k < smf.tracks.size(); ++k) {
            Track kept;
            for (const auto &e : smf.tracks[k])
                if (!isNote(e) || groups.value(k) == g)
                    kept.append(e);
            tracks.append(kept);
        }
        out.insert(g, writeSmf(smf.division, tracks));
    }
    return out;
}

// ================================================================ lines

Lines buildLines(const QList<RawToken> &toks, double cap) {
    Lines lines;
    Line cur;
    int width = 0;
    for (int i = 0; i < toks.size(); ++i) {
        const RawToken &tok = toks[i];
        const double t = tok.time;
        const double next = i + 1 < toks.size() ? toks[i + 1].time : t + 1.5;
        const double e = next > t ? std::min(next, t + cap) : t + 0.3;
        if (!cur.isEmpty()) {
            const double gap = t - cur.last().start;
            const bool wordBreak = tok.text.startsWith(' ') || cur.last().text.endsWith(' ');
            if (tok.breakBefore || gap > 4.0 || (width > 44 && wordBreak)) {
                lines.append(cur);
                cur.clear();
                width = 0;
            }
        }
        cur.append({t, e, tok.text});
        width += int(tok.text.size());
    }
    if (!cur.isEmpty())
        lines.append(cur);
    return lines;
}

Lines midiLyrics(const Smf &smf) {
    const auto f = smfTempo(smf);
    QList<QPair<qint64, QString>> raw;
    for (const auto &track : smf.tracks)
        raw += metaTexts(track, 0x05);
    if (raw.isEmpty()) {
        for (const auto &track : smf.tracks) {
            const auto ev = metaTexts(track, 0x01);
            if (std::any_of(ev.begin(), ev.end(), [](const auto &p) { return p.second.startsWith('@'); }))
                for (const auto &p : ev)
                    if (!p.second.startsWith('@'))
                        raw.append(p);
        }
    }
    std::stable_sort(raw.begin(), raw.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QList<RawToken> toks;
    bool pending = false;
    for (const auto &[t, text] : raw) {
        bool brk = pending || text.startsWith('/') || text.startsWith('\\');
        QString x = stripChars(text, "/\\", true, false);
        pending = x.endsWith('\n') || x.endsWith('\r');
        x = stripChars(x, "\r\n", true, true);
        if (x.isEmpty()) {
            pending = pending || brk;
            continue;
        }
        toks.append({f(t), x, brk});
    }
    return buildLines(toks);
}

Lines chorusMidLyrics(const Smf &smf) {
    const auto f = smfTempo(smf);
    for (const auto &track : smf.tracks) {
        if (trackName(track).toUpper() != "PART VOCALS")
            continue;
        QList<qint64> phrases;
        for (const auto &e : track)
            if ((e.status & 0xF0) == 0x90 && e.status != 0xFF && e.data.size() == 2 && quint8(e.data[0]) == 105
                && quint8(e.data[1]) > 0)
                phrases.append(e.tick);
        std::sort(phrases.begin(), phrases.end());
        return chLines(f, metaTexts(track, 0x05), phrases);
    }
    return {};
}

Lines chartLyrics(const QString &text) {
    static const QRegularExpression sectionRe("\\[(\\w+)\\]\\s*\\{(.*?)\\}",
                                              QRegularExpression::DotMatchesEverythingOption
                                                  | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression resolutionRe("Resolution\\s*=\\s*(\\d+)");
    static const QRegularExpression tempoRe("(\\d+)\\s*=\\s*B\\s+(\\d+)");
    static const QRegularExpression eventRe("(\\d+)\\s*=\\s*E\\s+\"([^\"]*)\"");
    QHash<QString, QString> sections;
    for (auto it = sectionRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        sections.insert(m.captured(1), m.captured(2));
    }
    const auto res = resolutionRe.match(sections.value("Song"));
    const int div = res.hasMatch() ? res.captured(1).toInt() : 192;
    QList<QPair<qint64, int>> tempo;
    for (auto it = tempoRe.globalMatch(sections.value("SyncTrack")); it.hasNext();) {
        const auto m = it.next();
        const qint64 bpm = m.captured(2).toLongLong();
        if (bpm)
            tempo.append({m.captured(1).toLongLong(), int(6e10 / double(bpm))});
    }
    const auto f = makeTempo(div, tempo);
    QList<QPair<qint64, QString>> lyr;
    QList<qint64> phrases;
    for (auto it = eventRe.globalMatch(sections.value("Events")); it.hasNext();) {
        const auto m = it.next();
        const qint64 t = m.captured(1).toLongLong();
        const QString x = m.captured(2);
        if (x.startsWith("lyric "))
            lyr.append({t, x.mid(6)});
        else if (x == "phrase_start")
            phrases.append(t);
    }
    std::sort(phrases.begin(), phrases.end());
    return chLines(f, lyr, phrases);
}

QHash<QString, QString> parseIni(const QString &text) {
    QHash<QString, QString> out;
    for (const QString &line : splitLines(text)) {
        const QString lead = line.trimmed();
        if (!line.contains('=') || lead.startsWith(';') || lead.startsWith('#') || lead.startsWith('['))
            continue;
        const int eq = int(line.indexOf('='));
        out.insert(line.left(eq).trimmed().toLower(), line.mid(eq + 1).trimmed());
    }
    return out;
}

// ================================================================ LRC

double lrcGetOffset(const QString &text) {
    for (const QString &line : splitLines(text)) {
        const auto m = tagRe().match(line);
        if (m.hasMatch() && m.captured(1).toLower() == "offset") {
            bool ok = false;
            const double ms = m.captured(2).trimmed().toDouble(&ok);
            return ok ? -ms / 1000.0 : 0.0;
        }
    }
    return 0.0;
}

bool lrcIsSuspect(const QString &text) {
    const QStringList lines = splitLines(text);
    return std::any_of(lines.begin(), lines.end(), [](const QString &l) { return suspectRe().match(l).hasMatch(); });
}

QString lrcKind(const QString &text) {
    bool line = false;
    for (const QString &ln : splitLines(text)) {
        if (wordStamp().match(ln).hasMatch())
            return "word";
        if (lineStamp().match(ln).hasMatch() && !QString(ln).remove(lineStamp()).trimmed().isEmpty())
            line = true;
    }
    return line ? "line" : "none";
}

QString lrcSetOffset(const QString &text, double seconds) {
    const qint64 ms = qint64(std::nearbyint(-seconds * 1000)); // half to even, like Python's round()
    const QString tag = ms ? QString("[offset:%1]").arg(ms) : QString();
    const QString eol = text.contains("\r\n") ? "\r\n" : "\n";
    QStringList out;
    bool placed = false;
    for (const QString &ln : splitLines(text, true)) {
        const auto m = tagRe().match(ln);
        const bool isOffset = m.hasMatch() && m.captured(1).toLower() == "offset";
        if (isOffset || suspectRe().match(ln).hasMatch()) {
            if (m.hasMatch() && !tag.isEmpty() && !placed) { // keep the first tag's spot, drop duplicates
                out.append(tag + ln.mid(stripChars(ln, "\r\n", false, true).size()));
                placed = true;
            }
            continue;
        }
        out.append(ln);
    }
    if (!tag.isEmpty() && !placed) { // after the leading [ar:] [ti:] block, else at the very top
        int at = 0;
        while (at < out.size() && tagRe().match(out[at]).hasMatch())
            ++at;
        out.insert(at, tag + eol);
    }
    return out.join(QString());
}

Lines parseLrc(const QString &text) {
    static const QRegularExpression wordRe("<(\\d+):(\\d+(?:\\.\\d+)?)>([^<]*)");
    static const QRegularExpression spaces("\\s+", QRegularExpression::UseUnicodePropertiesOption);
    QList<RawToken> toks;
    QList<QPair<double, QStringList>> plain;
    for (const QString &ln : splitLines(text)) {
        if (tagRe().match(ln).hasMatch()) // header or metadata, never lyrics
            continue;
        QList<double> stamps;
        for (auto it = lineStamp().globalMatch(ln); it.hasNext();) {
            const auto m = it.next();
            stamps.append(m.captured(1).toInt() * 60 + m.captured(2).toDouble());
        }
        const QString body = QString(ln).remove(lineStamp());
        QList<RawToken> words;
        int i = 0;
        for (auto it = wordRe.globalMatch(body); it.hasNext(); ++i) {
            const auto m = it.next();
            if (!m.captured(3).trimmed().isEmpty())
                words.append({m.captured(1).toInt() * 60 + m.captured(2).toDouble(), m.captured(3), i == 0});
        }
        if (i > 0)
            toks += words;
        else if (!body.trimmed().isEmpty())
            for (const double t : stamps)
                plain.append({t, body.split(spaces, Qt::SkipEmptyParts)});
    }
    std::stable_sort(plain.begin(), plain.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    // Line-timed LRC: each line's words spread over the time until the next
    // line, so the fill still moves word by word.
    for (int i = 0; i < plain.size(); ++i) {
        const double t = plain[i].first;
        const QStringList &ws = plain[i].second;
        const double next = i + 1 < plain.size() ? plain[i + 1].first : t + 4;
        const double span = std::max(1.0, std::min(next - t - 0.2, 0.45 * ws.size() + 0.8));
        int total = 0;
        for (const QString &w : ws)
            total += int(w.size()) + 1;
        double at = t;
        for (int k = 0; k < ws.size(); ++k) {
            toks.append({at, ws[k] + " ", k == 0});
            at += span * (ws[k].size() + 1) / total;
        }
    }
    std::stable_sort(toks.begin(), toks.end(), [](const RawToken &a, const RawToken &b) { return a.time < b.time; });
    return buildLines(toks);
}

// ================================================================ the stage

Page pickPage(const Lines &lines, double t) {
    int now = 0;
    for (int i = 0; i < lines.size() && !lines[i].isEmpty() && lines[i].first().start <= t; ++i)
        now = i;
    int page = now / 2 * 2;
    const int next = page + 2;
    if (next < lines.size() && !lines[next].isEmpty()) {
        const Line &last = lines[std::min<int>(page + 1, int(lines.size()) - 1)];
        const double bottomDone = last.isEmpty() ? 0 : last.last().end;
        // flip 1.5 s early so the singer can read ahead, never wiping a line still being sung
        if (t >= std::max(lines[next].first().start - 1.5, bottomDone))
            page = next;
    }
    return {now, page};
}

int countInDots(const Lines &lines, double t) {
    for (int ni = 0; ni < lines.size(); ++ni) {
        if (lines[ni].isEmpty() || lines[ni].first().start <= t)
            continue;
        const double prevEnd = ni && !lines[ni - 1].isEmpty() ? lines[ni - 1].last().end : -99;
        const double start = lines[ni].first().start;
        const double wait = start - t;
        if (wait <= 3.5 && start - prevEnd >= 6)
            return std::clamp(int(std::ceil(wait)), 1, 3);
        return 0;
    }
    return 0;
}

QVariantList toVariant(const Line &line) {
    QVariantList out;
    out.reserve(line.size());
    for (const Token &tok : line)
        out.append(QVariantMap{{"start", tok.start}, {"end", tok.end}, {"text", tok.text}});
    return out;
}

QString lineText(const Line &line) {
    QString out;
    for (const Token &tok : line)
        out += tok.text;
    return out.trimmed();
}

} // namespace Lyrics
