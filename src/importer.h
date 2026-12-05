#pragma once

#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <functional>

// Inbox -> song book: groups downloaded files by song, fetches lyrics from
// lrclib.net, moves them into a folder. A running app picks the new files up
// by itself (it watches its folders). Blocks: run it off the GUI thread.
namespace Importer {

// One song to import. files: the playable file(s) first, then a paired .lrc;
// a Chorus chart is one folder (dir). hasLrc: lyrics come with it (an .lrc,
// a chart, or CD+G graphics). kind: song | cdg | chorus.
struct Group {
    QString name;
    QStringList files;
    bool dir = false;
    bool hasLrc = false;
    QString kind = "song";
};

// Embedded {artist, title} via ffprobe; null strings when missing.
QPair<QString, QString> tags(const QString &path);
// "Artist - Title" from the file name, else from the tags; empty when neither says who sings it.
QString targetName(const QString &stem, const QString &path);
// The inbox's songs, in name order; files that name no artist go to `skipped`.
// Throws std::runtime_error when the inbox cannot be read.
QList<Group> plan(const QString &inbox, QStringList *skipped);
// Moves (or copies) the groups into dest, never overwriting and skipping songs
// the book already has under another file name. Returns the names imported;
// `say` gets one line per step. cfg is unused (kept for the callers' sake) and
// may be null. Throws std::runtime_error when a file cannot be moved or
// written; what was done before stays done.
QStringList importGroups(const QList<Group> &groups, const QString &dest, bool copy, bool fetchLyrics, QJsonObject *cfg,
                         const std::function<void(const QString &)> &say);
// Adds dest to cfg["folders"] (and saves cfg via Config::save) unless a
// configured folder already covers it. True when added.
bool ensureFolder(QJsonObject &cfg, const QString &dest, const QString &lang = {}, const QString &country = {});
// The first configured folder, else <Music>/Karaoke.
QString defaultDest(const QJsonObject &cfg);

// Test seam for the lyrics lookup (Lrclib::find on the file's length); empty = the real one.
using Finder = std::function<QPair<QString, QString>(const QString &artist, const QString &title, double dur)>;
void setFinder(Finder f);

} // namespace Importer
