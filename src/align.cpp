#include "align.h"

#include "difflib.h"

#include <QChar>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

// A port of kuraoke_kami/align.py. Where Python's str and re differ from Qt's
// (whitespace, \w, lower() and final sigma, isupper(), re.I on i/k/s, len() in
// code points), the helpers below follow Python.
namespace {

// str.isspace() and re's \s: the same set.
bool isPySpace(char32_t c) {
    return (c >= 0x09 && c <= 0x0d) || (c >= 0x1c && c <= 0x20) || c == 0x85 || c == 0xa0 || c == 0x1680
           || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f
           || c == 0x3000;
}

// Every whitespace character above is in the BMP, so one UTF-16 unit is enough.
bool isPySpace(QChar c) { return isPySpace(char32_t(c.unicode())); }

// re's \s as a character class.
const char *const kSpace =
    R"([\t-\r\x{1c}-\x{20}\x{85}\x{a0}\x{1680}\x{2000}-\x{200a}\x{2028}\x{2029}\x{202f}\x{205f}\x{3000}])";

// str.split() with no arguments.
QStringList pySplit(const QString &s) {
    QStringList out;
    qsizetype i = 0;
    const qsizetype n = s.size();
    while (i < n) {
        while (i < n && isPySpace(s[i]))
            ++i;
        const qsizetype start = i;
        while (i < n && !isPySpace(s[i]))
            ++i;
        if (i > start)
            out.append(s.mid(start, i - start));
    }
    return out;
}

QString pyLstrip(const QString &s) {
    qsizetype i = 0;
    while (i < s.size() && isPySpace(s[i]))
        ++i;
    return s.mid(i);
}

QString pyStrip(const QString &s) {
    qsizetype end = s.size();
    while (end > 0 && isPySpace(s[end - 1]))
        --end;
    return pyLstrip(s.left(end));
}

// str.splitlines(): \n, \r, \r\n, \v, \f, \x1c-\x1e, \x85, U+2028, U+2029.
QStringList pySplitlines(const QString &s) {
    QStringList out;
    qsizetype start = 0;
    const qsizetype n = s.size();
    for (qsizetype i = 0; i < n; ++i) {
        const char16_t c = s[i].unicode();
        const bool brk = c == u'\n' || c == u'\r' || c == 0x0b || c == 0x0c || (c >= 0x1c && c <= 0x1e)
                         || c == 0x85 || c == 0x2028 || c == 0x2029;
        if (!brk)
            continue;
        out.append(s.mid(start, i - start));
        if (c == u'\r' && i + 1 < n && s[i + 1] == u'\n')
            ++i;
        start = i + 1;
    }
    if (start < n)
        out.append(s.mid(start));
    return out;
}

qsizetype pyLen(const QString &s) { return s.toUcs4().size(); }

bool inRanges(char32_t c, std::initializer_list<std::pair<char32_t, char32_t>> ranges) {
    for (const auto &[lo, hi] : ranges) {
        if (c >= lo && c <= hi)
            return true;
    }
    return false;
}

// str.isupper() on one character: Lu, or Other_Uppercase.
bool isPyUpper(char32_t c) {
    return QChar::category(c) == QChar::Letter_Uppercase
           || inRanges(c, {{0x2160, 0x216f}, {0x24b6, 0x24cf}, {0x1f130, 0x1f149}, {0x1f150, 0x1f169},
                           {0x1f170, 0x1f189}});
}

// Unicode Cased, for the characters where it decides anything (case-ignorable
// ones are skipped before it is asked).
bool isCased(char32_t c) {
    const auto cat = QChar::category(c);
    return cat == QChar::Letter_Uppercase || cat == QChar::Letter_Lowercase || cat == QChar::Letter_Titlecase
           || c == 0xaa || c == 0xba
           || inRanges(c, {{0x2160, 0x217f}, {0x24b6, 0x24e9}, {0x1f130, 0x1f149}, {0x1f150, 0x1f169},
                           {0x1f170, 0x1f189}});
}

// Unicode Case_Ignorable.
bool isCaseIgnorable(char32_t c) {
    switch (QChar::category(c)) {
    case QChar::Mark_NonSpacing:
    case QChar::Mark_Enclosing:
    case QChar::Other_Format:
    case QChar::Letter_Modifier:
    case QChar::Symbol_Modifier:
        return true;
    default:
        break;
    }
    switch (c) {
    case 0x27: case 0x2e: case 0x3a: case 0xb7: case 0x387: case 0x55f: case 0x5f4: case 0x2018: case 0x2019:
    case 0x2024: case 0x2027: case 0xfe13: case 0xfe52: case 0xfe55: case 0xff07: case 0xff0e: case 0xff1a:
        return true;
    default:
        return false;
    }
}

// str.lower(): QString::toLower() plus Python's final-sigma rule for U+03A3.
QString pyLower(const QString &s) {
    const QList<uint> cps = s.toUcs4();
    const qsizetype n = cps.size();
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < n; ++i) {
        const char32_t c = cps[i];
        if (c != 0x3a3) {
            out += QString::fromUcs4(&c, 1).toLower();
            continue;
        }
        qsizetype j = i - 1;
        while (j >= 0 && isCaseIgnorable(cps[j]))
            --j;
        bool final = j >= 0 && isCased(cps[j]);
        if (final && i + 1 < n) {
            j = i + 1;
            while (j < n && isCaseIgnorable(cps[j]))
                ++j;
            final = j == n || !isCased(cps[j]);
        }
        out += QChar(final ? u'\u03c2' : u'\u03c3');
    }
    return out;
}

// float(x) for a JSON number (or numeric string, or bool).
double pyFloat(const QJsonValue &v) {
    if (v.isDouble())
        return v.toDouble();
    if (v.isString())
        return pyStrip(v.toString()).toDouble();
    if (v.isBool())
        return v.toBool() ? 1.0 : 0.0;
    return 0.0;
}

// Python's re.I matches i with İ and ı, k with K (Kelvin) and s with ſ; PCRE2
// caseless does not match all of them, so they are spelled out.
QString pyCaseless(const QString &word) {
    QString out;
    for (QChar c : word) {
        if (c == u'i')
            out += QStringLiteral("[i\\x{130}\\x{131}]");
        else if (c == u'k')
            out += QStringLiteral("[k\\x{212a}]");
        else if (c == u's')
            out += QStringLiteral("[s\\x{17f}]");
        else
            out += c;
    }
    return out;
}

// [Verse 1], (Chorus), [Outro x2]: headers, not sung. Other lines in
// parentheses, "(Ah)", are sung ad-libs and stay.
const QRegularExpression &sectionRe() {
    static const QRegularExpression re(
        QStringLiteral("^%1*(\\[[^\\]]*\\]|\\((%2)[^)]*\\))%1*$")
            .arg(QLatin1String(kSpace),
                 pyCaseless(QStringLiteral("intro|verse|pre-?chorus|chorus|refrain|hook|bridge|outro|interlude|"
                                           "instrumental|break|solo|ritornello|strofa|rit\\.?"))),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

const QRegularExpression &stampRe() {
    static const QRegularExpression re(
        QStringLiteral(R"(\[\p{Nd}+:\p{Nd}+(?:\.\p{Nd}+)?\]|<\p{Nd}+:\p{Nd}+(?:\.\p{Nd}+)?>)"));
    return re;
}

// [ar:..] [offset:..] [kk:..]
const QRegularExpression &tagRe() {
    static const QRegularExpression re(
        QStringLiteral(R"(^%1*\[[a-z\x{130}\x{131}\x{17f}\x{212a}]+:.*\]%1*$)").arg(QLatin1String(kSpace)),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

const QRegularExpression &stampLineRe() {
    static const QRegularExpression re(QStringLiteral(R"(^%1*\[\p{Nd})").arg(QLatin1String(kSpace)));
    return re;
}

// Runs of lines without a recognised word: share the time before the next
// recognised line, one typical gap each.
void spreadUnmatched(QList<Align::TimedLine> &out, const QList<bool> &hit) {
    const qsizetype n = out.size();
    QList<double> starts;
    starts.reserve(n);
    for (const auto &ln : out)
        starts.append(ln.isEmpty() ? 0.0 : ln[0].time);
    QList<double> gaps;
    for (qsizetype k = 0; k + 1 < n; ++k) {
        const double a = starts[k], b = starts[k + 1];
        if (hit[k] && hit[k + 1] && b > a)
            gaps.append(b - a);
    }
    std::sort(gaps.begin(), gaps.end());
    const double gap = gaps.isEmpty() ? 4.0 : gaps[gaps.size() / 2];
    qsizetype i = 0;
    while (i < n) {
        if (hit[i] || out[i].isEmpty()) {
            ++i;
            continue;
        }
        qsizetype j = i;
        while (j < n && !hit[j])
            ++j;
        const std::optional<double> nxt = j < n ? std::optional<double>(starts[j]) : std::nullopt;
        const std::optional<double> prv =
            (i && !out[i - 1].isEmpty()) ? std::optional<double>(out[i - 1].last().time + 0.4) : std::nullopt;
        const double run = double(j - i);
        const double prvOr0 = prv && *prv != 0.0 ? *prv : 0.0;   // Python: prv or 0.0
        const double lo = std::max(prvOr0, nxt ? *nxt - gap * run : prvOr0);
        const double hi = nxt ? *nxt - 0.2 : lo + gap * run;
        const double step = std::max(0.3, (hi - lo) / run);
        for (qsizetype k = i; k < j; ++k) {
            const double st = lo + step * double(k - i);
            const qsizetype words = out[k].size();
            for (qsizetype m = 0; m < words; ++m)
                out[k][m].time = st + step * 0.8 * double(m) / double(words);
        }
        i = j;
    }
}

} // namespace

namespace Align {

QString stamp(double t) {
    t = std::max(0.0, t);
    // Python's float // and %: fmod, then floor with its rounding fix.
    const double mod = std::fmod(t, 60.0);
    const double div = (t - mod) / 60.0;
    double floordiv = 0.0;
    if (div != 0.0) {
        floordiv = std::floor(div);
        if (div - floordiv > 0.5)
            floordiv += 1.0;
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "%02lld:%05.2f", static_cast<long long>(floordiv), mod);
    return QString::fromLatin1(buf);
}

QString norm(const QString &word) {
    QString out;
    for (char32_t c : pyLower(word).toUcs4()) {
        const auto cat = QChar::category(c);
        const bool keep = c == u'_' || (cat >= QChar::Number_DecimalDigit && cat <= QChar::Number_Other)
                          || (cat >= QChar::Letter_Uppercase && cat <= QChar::Letter_Other);
        if (keep)
            out += QString::fromUcs4(&c, 1);
    }
    return out;
}

QStringList textLines(const QString &text) {
    QStringList out;
    for (const QString &raw : pySplitlines(text)) {
        if (tagRe().match(raw).hasMatch() && !stampLineRe().match(raw).hasMatch())
            continue;
        QString ln = raw;
        ln.replace(stampRe(), QStringLiteral(" "));
        ln = pySplit(ln).join(u' ');
        if (!ln.isEmpty() && !sectionRe().match(ln).hasMatch())
            out.append(ln);
    }
    return out;
}

QList<Word> transcriptWords(const QJsonArray &segments) {
    QList<Word> out;
    for (const QJsonValue &s : segments) {
        for (const QJsonValue &w : s.toObject().value(QLatin1String("words")).toArray()) {
            const QJsonObject word = w.toObject();
            const QString n = norm(word.value(QLatin1String("w")).toString());
            if (!n.isEmpty())
                out.append({n, pyFloat(word.value(QLatin1String("s")))});
        }
    }
    return out;
}

Result align(const QStringList &lines, const QJsonArray &segments) {
    const QList<Word> tw = transcriptWords(segments);
    QList<QPair<qsizetype, QString>> lw;
    for (qsizetype li = 0; li < lines.size(); ++li) {
        for (const QString &w : pySplit(lines[li]))
            lw.append({li, w});
    }
    const qsizetype count = lw.size();
    QList<double> t(count, 0.0);
    QList<bool> known(count, false);
    QStringList a, b;
    for (const auto &[li, w] : lw)
        a.append(norm(w));
    for (const Word &w : tw)
        b.append(w.text);
    for (const Difflib::Block &blk : Difflib::matchingBlocks(a, b)) {
        for (int k = 0; k < blk.size; ++k) {
            t[blk.a + k] = tw[blk.b + k].time;
            known[blk.a + k] = true;
        }
    }
    Result res;
    res.hit = QList<bool>(lines.size(), false);
    qsizetype knownCount = 0;
    for (qsizetype i = 0; i < count; ++i) {
        if (known[i]) {
            res.hit[lw[i].first] = true;
            ++knownCount;
        }
    }
    // The nearest matched word on each side of every position.
    QList<qsizetype> prevKnown(count, -1), nextKnown(count, -1);
    for (qsizetype i = 0, last = -1; i < count; ++i) {
        prevKnown[i] = last;
        if (known[i])
            last = i;
    }
    for (qsizetype i = count - 1, last = -1; i >= 0; --i) {
        nextKnown[i] = last;
        if (known[i])
            last = i;
    }
    for (qsizetype i = 0; i < count; ++i) {         // interpolate inside and around matched words
        if (known[i])
            continue;
        const qsizetype prv = prevKnown[i], nxt = nextKnown[i];
        if (prv >= 0 && nxt >= 0)
            t[i] = t[prv] + (t[nxt] - t[prv]) * double(i - prv) / double(nxt - prv);
        else if (prv >= 0)
            t[i] = t[prv] + 0.4 * double(i - prv);
        else if (nxt >= 0)
            t[i] = t[nxt] - 0.4 * double(nxt - i);
        else
            t[i] = 0.0;
    }
    res.lines = QList<TimedLine>(lines.size());
    for (qsizetype i = 0; i < count; ++i)
        res.lines[lw[i].first].append({lw[i].second, t[i]});
    spreadUnmatched(res.lines, res.hit);
    res.share = double(knownCount) / double(std::max<qsizetype>(1, count));
    return res;
}

QString toLrc(const QStringList &header, const QList<TimedLine> &timed) {
    QStringList rows = header;
    for (const TimedLine &ln : timed) {
        if (ln.isEmpty())
            continue;
        QStringList words;
        for (const Word &w : ln)
            words.append(QStringLiteral("<%1>%2").arg(stamp(w.time), w.text));
        rows.append(QStringLiteral("[%1]").arg(stamp(ln[0].time)) + words.join(u' '));
    }
    return rows.join(u'\n') + u'\n';
}

QList<QList<HeardWord>> transcriptLines(const QJsonArray &segments, int width) {
    QList<QList<HeardWord>> lines;
    for (const QJsonValue &s : segments) {
        QList<HeardWord> ws;
        for (const QJsonValue &w : s.toObject().value(QLatin1String("words")).toArray()) {
            const QJsonObject word = w.toObject();
            const QString text = word.value(QLatin1String("w")).toString();
            if (!pyStrip(text).isEmpty())
                ws.append({text, pyFloat(word.value(QLatin1String("s"))), pyFloat(word.value(QLatin1String("e")))});
        }
        if (ws.isEmpty())
            continue;
        qsizetype chars = 0;
        for (const HeardWord &w : ws)
            chars += pyLen(w.text);
        qsizetype cut = -1;
        if (chars > width) {
            double best = 0;
            for (qsizetype k = 2; k < ws.size() - 1; ++k) {
                const QList<uint> first = pyStrip(ws[k].text).left(2).toUcs4();
                if (first.isEmpty() || !isPyUpper(first[0]))
                    continue;
                const double pause = ws[k].start - ws[k - 1].end;
                if (cut < 0 || pause > best) {     // max() keeps the first of equal pauses
                    cut = k;
                    best = pause;
                }
            }
        }
        if (cut >= 0) {
            lines.append(ws.mid(0, cut));
            lines.append(ws.mid(cut));
        } else {
            lines.append(ws);
        }
    }
    return lines;
}

QString transcriptLrc(const QStringList &header, const QJsonArray &segments) {
    QStringList rows = header;
    for (const QList<HeardWord> &p : transcriptLines(segments)) {
        // each token keeps its own leading space from the recogniser, so "dell" + "'amico" glue back together
        QString row = QStringLiteral("[%1]").arg(stamp(p[0].start));
        for (qsizetype i = 0; i < p.size(); ++i)
            row += QStringLiteral("<%1>").arg(stamp(p[i].start)) + (i == 0 ? pyLstrip(p[i].text) : p[i].text);
        rows.append(row);
    }
    return rows.join(u'\n') + u'\n';
}

} // namespace Align
