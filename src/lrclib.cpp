#include "lrclib.h"

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

#include "difflib.h"
#include "library.h"
#include "proc.h"

namespace Lrclib {

namespace {

const QString DefaultBase = "https://lrclib.net/api/";
constexpr int Backoff = 2;            // seconds; multiplied by the attempt number
constexpr int TimeoutMs = 15000;
const QString Suspect = "kk:suspect"; // a line the app reads: lyrics may be out of sync
const QString Untimed = "kk:untimed"; // plain lyrics spread over the track by guesswork

// Test seams; set only while no lookup runs.
Getter g_getter;
QString g_base;
std::function<void(int)> g_sleeper;
std::function<double(const QString &)> g_length;

QRegularExpression re(const QString &pattern) {
    return QRegularExpression(pattern, QRegularExpression::UseUnicodePropertiesOption);
}
const QRegularExpression &lineStamp() {
    static const QRegularExpression r = re("\\[(\\d+):(\\d+(?:\\.\\d+)?)\\]");
    return r;
}
const QRegularExpression &wordStamp() {
    static const QRegularExpression r = re("<(\\d+):(\\d+(?:\\.\\d+)?)>");
    return r;
}

// Python's str.splitlines(): every line break it knows, no empty last line.
QStringList splitLines(const QString &s) {
    QStringList out;
    QString cur;
    for (int i = 0; i < s.size(); ++i) {
        const char16_t c = s.at(i).unicode();
        if (c == '\n' || c == '\r' || c == 0x0b || c == 0x0c || c == 0x1c || c == 0x1d || c == 0x1e || c == 0x85
            || c == 0x2028 || c == 0x2029) {
            out << cur;
            cur.clear();
            if (c == '\r' && i + 1 < s.size() && s.at(i + 1) == '\n')
                ++i;
        } else {
            cur += s.at(i);
        }
    }
    if (!cur.isEmpty())
        out << cur;
    return out;
}

// Python's str.strip("\n").
QString stripNewlines(const QString &s) {
    int a = 0, b = int(s.size());
    while (a < b && s.at(a) == '\n')
        ++a;
    while (b > a && s.at(b - 1) == '\n')
        --b;
    return s.mid(a, b - a);
}

// Python's truthiness of a JSON value.
bool truthy(const QJsonValue &v) {
    switch (v.type()) {
    case QJsonValue::Bool: return v.toBool();
    case QJsonValue::Double: return v.toDouble() != 0;
    case QJsonValue::String: return !v.toString().isEmpty();
    case QJsonValue::Array: return !v.toArray().isEmpty();
    case QJsonValue::Object: return !v.toObject().isEmpty();
    default: return false;
    }
}

// Python's str() of a JSON value (ids print as 7, not 7.0).
QString pyStr(const QJsonValue &v) {
    if (v.isString())
        return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == std::floor(d) && std::abs(d) < 1e15 ? QString::number(qint64(d)) : QString::number(d);
    }
    if (v.isBool())
        return v.toBool() ? "True" : "False";
    return "None";
}

// `v or ""` as text.
QString orEmpty(const QJsonValue &v) { return truthy(v) ? pyStr(v) : QString(); }

// lrclib sometimes stores the word "null" as a value: treat it as missing.
QString text(const QJsonValue &v) {
    const QString s = orEmpty(v).trimmed();
    const QString low = s.toLower();
    return low == "null" || low == "none" || low == "undefined" ? QString() : s;
}

QString clean(const QString &name) {
    static const QRegularExpression brackets = re("\\s*[\\(\\[].*?[\\)\\]]");
    QString s = name;
    s.remove(brackets);
    s.remove(Library::trailJunk());
    return s.trimmed();
}

// First 4 non-empty text lines, without timestamps.
QJsonArray preview(const QString &lyrics) {
    static const QRegularExpression ws = re("\\s+");
    QJsonArray out;
    for (QString ln : splitLines(lyrics)) {
        ln.remove(lineStamp());
        ln.remove(wordStamp());
        ln = ln.trimmed();
        if (!ln.isEmpty())
            out.append(ln.split(ws, Qt::SkipEmptyParts).join(' '));
        if (out.size() == 4)
            break;
    }
    return out;
}

// One lrclib record -> a candidate, or nothing when it has no usable lyrics
// or is way off in length.
std::optional<QJsonObject> candidate(const QJsonObject &h, double dur) {
    const QString lyrics = truthy(h.value("syncedLyrics")) ? pyStr(h.value("syncedLyrics"))
                                                            : orEmpty(h.value("plainLyrics"));
    if (lyrics.trimmed().isEmpty())
        return std::nullopt;
    const double d = truthy(h.value("duration")) ? h.value("duration").toDouble() : 0.0;
    const double delta = dur > 0 ? std::abs(d - dur) : 0.0;
    if (dur > 0 && delta > 20) // another cut of the song: its timing would be wrong
        return std::nullopt;
    const QJsonValue id = h.value("id");
    return QJsonObject{
        {"id", id.isUndefined() ? QJsonValue(QJsonValue::Null) : id},
        {"artist", orEmpty(h.value("artistName"))},
        {"title", truthy(h.value("trackName")) ? pyStr(h.value("trackName")) : orEmpty(h.value("name"))},
        {"album", text(h.value("albumName"))},
        {"duration", d},
        {"delta", delta},
        {"synced", truthy(h.value("syncedLyrics"))},
        {"lyrics", lyrics},
        {"preview", preview(lyrics)},
    };
}

// Python's urlencode(): every value percent-encoded, spaces as '+'.
QString encode(const QUrlQuery &query) {
    QStringList parts;
    for (const auto &[k, v] : query.queryItems(QUrl::FullyDecoded))
        parts << QString::fromLatin1(QUrl::toPercentEncoding(k, " ").replace(' ', '+')) + "="
                     + QString::fromLatin1(QUrl::toPercentEncoding(v, " ").replace(' ', '+'));
    return parts.join('&');
}

void pause(int seconds) {
    if (g_sleeper)
        g_sleeper(seconds);
    else
        QThread::sleep(std::chrono::seconds(seconds));
}

QString stamp(double t) {
    const qint64 cs = qint64(std::nearbyint(std::max(0.0, t) * 100)); // Python's round(): half to even
    return QString::asprintf("[%02lld:%05.2f]", cs / 6000, double(cs % 6000) / 100);
}

QStringList header(const QJsonObject &c, double dur) {
    QStringList head{"[ar:" + c.value("artist").toString() + "]", "[ti:" + c.value("title").toString() + "]"};
    if (truthy(c.value("album")))
        head << "[al:" + pyStr(c.value("album")) + "]";
    if (dur > 0)
        head << QString::asprintf("[length:%02d:%02d]", int(dur) / 60, int(dur) % 60);
    head << "[re:lrclib #" + pyStr(c.value("id")) + "]";
    return head;
}

// Letters and digits only, lowercased: what artist names are compared by.
QString key(const QString &s) {
    QString out;
    for (const char32_t c : s.toLower().toUcs4()) {
        const auto cat = QChar::category(c);
        if ((cat >= QChar::Number_DecimalDigit && cat <= QChar::Number_Other)
            || (cat >= QChar::Letter_Uppercase && cat <= QChar::Letter_Other))
            out += QString::fromUcs4(&c, 1);
    }
    return out;
}

} // namespace

QString userAgent() {
    return QStringLiteral("kurakami/" KURAKAMI_VERSION " (https://github.com/nodaysidle/kurakami)");
}

void setGetter(Getter g) { g_getter = std::move(g); }
void setBaseUrl(const QString &url) { g_base = url; }
void setSleeper(std::function<void(int)> s) { g_sleeper = std::move(s); }
void setLength(std::function<double(const QString &)> f) { g_length = std::move(f); }

QJsonValue get(const QString &path, const QUrlQuery &query, QString *error, int tries) {
    if (error)
        error->clear();
    if (g_getter)
        return g_getter(path, query, error);
    const QUrl url((g_base.isEmpty() ? DefaultBase : g_base) + path + "?" + encode(query));
    auto fail = [&](const QString &reason) {
        if (error)
            *error = reason;
        return QJsonValue(QJsonValue::Null);
    };
    for (int i = 0; i < tries; ++i) {
        double wait = Backoff * (i + 1);
        QNetworkAccessManager nam;
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
        request.setTransferTimeout(TimeoutMs);
        QNetworkReply *reply = nam.get(request);
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        if (!reply->isFinished())
            loop.exec();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 200 && status < 300) {
            QJsonParseError parsed;
            const QJsonValue value = QJsonValue::fromJson(reply->readAll(), &parsed);
            if (parsed.error != QJsonParseError::NoError)
                return fail("bad response"); // retrying will not help
            return value;
        }
        if (status == 404)
            return QJsonValue(QJsonValue::Null);
        if (status != 0 && status != 429 && status < 500)
            return fail(QString("HTTP %1").arg(status));
        if (status != 0) { // 429 and 503 carry Retry-After; the docs ask clients to honour it
            bool ok = false;
            const double after = reply->rawHeader("Retry-After").trimmed().toDouble(&ok);
            if (ok && std::isfinite(after))
                wait = std::max(wait, std::min(10.0, after));
        }
        // status 0: refused, reset or timed out; try again
        if (i + 1 < tries)
            pause(int(std::ceil(wait)));
    }
    return fail("service unavailable");
}

double length(const QString &path) {
    if (g_length)
        return g_length(path);
    const Proc::Result r = Proc::run({"ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", path});
    bool ok = false;
    const double d = QString::fromUtf8(r.out).trimmed().toDouble(&ok);
    return ok ? d : 0.0;
}

QList<QJsonObject> candidates(const QString &artistIn, const QString &titleIn, double dur, QString *error) {
    if (error)
        error->clear();
    const QString artist = artistIn.trimmed(), title = clean(titleIn);
    if (title.isEmpty())
        return {};
    const qint64 secs = qint64(std::nearbyint(dur));
    QList<QPair<QString, QUrlQuery>> queries;
    auto q = [](std::initializer_list<QPair<QString, QString>> items) {
        QUrlQuery u;
        u.setQueryItems(items);
        return u;
    };
    if (!artist.isEmpty() && secs >= 1 && secs <= 3600)
        queries.append({"get", q({{"artist_name", artist}, {"track_name", title}, {"duration", QString::number(secs)}})});
    if (!artist.isEmpty()) {
        queries.append({"search", q({{"artist_name", artist}, {"track_name", title}})});
        queries.append({"search", q({{"q", artist + " " + title}})});
    }
    queries.append({"search", q({{"track_name", title}})}); // catches artist typos
    QSet<QString> seen;
    QList<QJsonObject> out;
    QString firstError;
    for (const auto &[path, query] : queries) {
        QString err;
        const QJsonValue data = get(path, query, &err);
        if (!err.isEmpty()) {
            if (firstError.isEmpty())
                firstError = err;
            continue;
        }
        QJsonArray records;
        if (data.isObject())
            records.append(data);
        else if (data.isArray())
            records = data.toArray();
        for (const QJsonValue &h : records) {
            if (!h.isObject())
                continue;
            const auto c = candidate(h.toObject(), dur);
            if (!c)
                continue;
            const QJsonValue id = c->value("id");
            const QString k = id.isNull() ? "\x1f" + c->value("artist").toString() + "\x1f" + c->value("title").toString()
                                                + "\x1f" + QString::number(c->value("duration").toDouble())
                                          : "id:" + pyStr(id);
            if (!seen.contains(k)) {
                seen.insert(k);
                out.append(*c);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const QJsonObject &a, const QJsonObject &b) {
        const bool sa = a.value("synced").toBool(), sb = b.value("synced").toBool();
        if (sa != sb)
            return sa;
        return a.value("delta").toDouble() < b.value("delta").toDouble();
    });
    if (out.isEmpty() && error)
        *error = firstError;
    return out;
}

bool plausible(const QString &lrc, double dur) {
    if (dur <= 0)
        return true;
    QList<double> starts;
    for (const QString &ln : splitLines(lrc)) {
        const auto m = lineStamp().match(ln);
        if (m.hasMatch()) {
            starts << m.captured(1).toInt() * 60 + m.captured(2).toDouble();
            continue;
        }
        double first = -1;
        for (auto it = wordStamp().globalMatch(ln); it.hasNext();) {
            const auto w = it.next();
            const double t = w.captured(1).toInt() * 60 + w.captured(2).toDouble();
            first = first < 0 ? t : std::min(first, t);
        }
        if (first >= 0)
            starts << first;
    }
    if (starts.isEmpty())
        return true;
    const double last = *std::max_element(starts.begin(), starts.end());
    return last <= dur && last >= dur / 2;
}

QString toLrc(const QJsonObject &c, double dur) {
    QStringList head = header(c, dur);
    const QString lyrics = c.value("lyrics").toString();
    if (truthy(c.value("synced"))) {
        const QString body = stripNewlines(lyrics);
        if (!body.trimmed().isEmpty()) {
            if (!plausible(body, dur))
                head << "[" + Suspect + "]";
            return (head + splitLines(body)).join('\n') + "\n";
        }
    }
    QStringList lines;
    for (const QString &ln : splitLines(lyrics))
        if (!ln.trimmed().isEmpty())
            lines << ln.trimmed();
    head << "[" + Untimed + "]" << "[" + Suspect + "]";
    const double a = 0.08 * dur, b = 0.92 * dur;
    const double step = (b - a) / std::max(1, int(lines.size()) - 1);
    for (int i = 0; i < lines.size(); ++i) {
        const double t = dur > 0 ? a + i * step : 4.0 * (i + 1); // no length: 4 s a line
        head << stamp(t) + " " + lines[i];
    }
    return head.join('\n') + "\n";
}

bool sameArtist(const QString &a, const QString &b) {
    const QString x = key(a), y = key(b);
    if (x.isEmpty() || y.isEmpty())
        return true; // nothing to compare against
    return x.contains(y) || y.contains(x) || Difflib::ratio(x, y) >= 0.6;
}

QPair<QString, QString> find(const QString &artist, const QString &title, double dur) {
    QString error;
    const QList<QJsonObject> cands = candidates(artist, title, dur, &error);
    for (const QJsonObject &best : cands) {
        if (best.value("delta").toDouble() > 8 || !sameArtist(artist, best.value("artist").toString()))
            continue;
        const QString text = toLrc(best, dur);
        const QString info = best.value("artist").toString() + " - " + best.value("title").toString();
        if (text.contains("[" + Untimed + "]"))
            return {text, info + " (untimed)"};
        if (text.contains("[" + Suspect + "]"))
            return {text, info + " (suspect)"};
        return {text, info};
    }
    return {QString(), error.isEmpty() ? "no match" : error};
}

} // namespace Lrclib
