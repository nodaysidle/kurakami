#pragma once

#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <optional>

// The song book: the configured folders scanned into SQLite
// (Paths::dbFile(), the same file and schema the Python app used). Song
// numbers are stable per file, renames included. Every call opens its own
// connection, so any thread may call any function.
namespace Library {

// One open connection, closed and removed when it goes out of scope. Declare
// it before any QSqlQuery that uses it.
class Db {
public:
    Db();
    ~Db();
    Db(const Db &) = delete;
    Db &operator=(const Db &) = delete;
    QSqlDatabase &handle() { return m_db; }
    bool isOpen() const { return m_db.isOpen(); }
    QString error() const { return m_error; }

private:
    QString m_name;
    QSqlDatabase m_db;
    QString m_error;
};

// Python's pathlib rules (3.14): suffix from the last dot after any leading dots.
QString suffix(const QString &name);
QString stem(const QString &name);
QString fileName(const QString &path);
// Python's string order (by code point), for listings that must come out in the Python app's order.
bool pyLess(const QString &a, const QString &b);

// The suffixes (lowercase, with the dot) of each kind the song book plays.
const QSet<QString> &audioExts();
const QSet<QString> &videoExts();
const QSet<QString> &midiExts();
// "Title Official Video" without brackets at the end of a name (cleanStem drops it).
const QRegularExpression &trailJunk();

// "artist title" lowercased, bracketed parts removed, only letters, digits and _ kept.
QString norm(const QString &title, const QString &artist);
// "ARTIST_-_CUORICINI (Official Video) [dQw4w9WgXcQ]" -> "Artist - Cuoricini".
QString cleanStem(const QString &stem);
// "Artist - Title (feat. Guest)" -> {title, artist}. Display only: files are never renamed.
QPair<QString, QString> splitName(const QString &stem);

struct Item {
    QString path, kind, title, artist;
};
// Every playable item under root, in the Python app's order (it decides new numbers).
QList<Item> walk(const QString &root);

// The song's sibling .lrc (case-insensitive stem), or empty. Chorus folders carry theirs inside.
QString lrcFor(const QString &songPath);
// Where a newly fetched .lrc goes.
QString lrcTarget(const QString &songPath);
// word | line | suspect | embedded | cdg | none.
QString lyricsStatus(const QString &path, const QString &kind);
// Replaces an .lrc atomically (UTF-8). False with a reason when it could not.
bool writeLrc(const QString &path, const QString &text, QString *error = nullptr);
QString readText(const QString &path, bool *ok = nullptr);

// Index every folder in cfg["folders"]; rebuild wipes the book and renumbers.
// renamed(old, new) is called for each row whose file was renamed (its number
// and id are kept). Returns the number of songs, or -1 with `error`.
int scan(const QJsonObject &cfg, bool rebuild = false, const std::function<void(int)> &progress = {},
         const std::function<void(const QString &, const QString &)> &renamed = {}, QString *error = nullptr);
// Re-read one row's lyrics status after its .lrc changed: the status, or empty if not in the book.
QString refresh(const QString &path);

struct Query {
    QString text;
    QStringList langs, countries;
    bool dedupe = false;
    int limit = 200;
    int offset = 0;
    bool missing = false;
    bool byNumber = false;
    std::optional<qint64> fromNumber;
};
// Rows as maps (column -> value), and whether more follow.
QPair<QVariantList, bool> query(const Query &q);
QVariantMap get(qint64 id);
QVariantMap byNumber(qint64 number);
// {lang: [...], country: [...], total, missing}
QVariantMap facets();

} // namespace Library
