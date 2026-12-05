#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QPair>
#include <QString>
#include <QUrlQuery>
#include <functional>

// Timed-lyrics lookup on lrclib.net (a free community database). Sends only
// the artist, the title and the track length. Every call that reaches the
// network blocks: run it off the GUI thread.
namespace Lrclib {

// "kurakami/<version> (https://github.com/nodaysidle/kurakami)"
QString userAgent();

// GET <base><path>?query -> the parsed JSON, or null. 404 is "no hit" (null,
// no error); 429, 5xx, timeouts and refused connections are tried `tries`
// times with a growing pause (Retry-After honoured, up to 10 s); any other
// answer fails at once with a reason in `error`. Runs its own
// QNetworkAccessManager and QEventLoop, so it works on any thread.
QJsonValue get(const QString &path, const QUrlQuery &query, QString *error, int tries = 3);

// Test seams. An empty function puts the real one back.
using Getter = std::function<QJsonValue(const QString &path, const QUrlQuery &query, QString *error)>;
void setGetter(Getter g);            // replaces get() entirely, retries included
void setBaseUrl(const QString &url); // default https://lrclib.net/api/; empty = the default
void setSleeper(std::function<void(int seconds)> s);
void setLength(std::function<double(const QString &path)> f);

// Track length in seconds by ffprobe, 0 when unknown.
double length(const QString &path);

// Ranked candidates: synced lyrics first, then the closest length. Each has
// id, artist, title, album, duration, delta (seconds off the file), synced,
// lyrics (the text to_lrc uses) and preview (the first four lines). Records
// more than 20 s off a known length are dropped: another cut of the song.
// Empty with a reason in `error` when every query failed.
QList<QJsonObject> candidates(const QString &artist, const QString &title, double dur, QString *error);

// False when the last stamped line starts after the track ends or before its
// halfway point (lyrics of a much longer cut). A long quiet outro is normal.
bool plausible(const QString &lrc, double dur);

// Candidate -> .lrc text. Plain-only lyrics are spread between 8% and 92% of
// the track (4 s a line without a length) and flagged [kk:untimed][kk:suspect].
QString toLrc(const QJsonObject &candidate, double dur);

// Loose artist match: catches typos (Fedezz / Fedez) but not another singer.
bool sameArtist(const QString &a, const QString &b);

// The best candidate within 8 s of the file by (nearly) the same artist:
// {lrc text, "Artist - Title" (+ " (untimed)" / " (suspect)")}, or
// {QString(), reason}.
QPair<QString, QString> find(const QString &artist, const QString &title, double dur);

} // namespace Lrclib
