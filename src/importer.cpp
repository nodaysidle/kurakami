#include "importer.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSqlQuery>
#include <QStandardPaths>
#include <algorithm>
#include <stdexcept>

#include "config.h"
#include "library.h"
#include "lrclib.h"
#include "lyrics.h"
#include "paths.h"
#include "proc.h"

namespace Importer {

namespace {

const QString Lrc = ".lrc";
Finder g_finder;

[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

bool isSong(const QString &ext) {
    return Library::audioExts().contains(ext) || Library::videoExts().contains(ext) || Library::midiExts().contains(ext)
           || ext == ".cdg";
}

QString join(const QString &dir, const QString &name) { return dir.endsWith('/') ? dir + name : dir + "/" + name; }

// Path(p).expanduser(): "~" expanded, doubled and trailing slashes dropped.
QString normalPath(const QString &p) { return QDir::cleanPath(Paths::expandUser(p)); }

// Names in a folder, in Python's sorted() order.
QStringList listing(const QString &dir) {
    QStringList names = QDir(dir).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                                            QDir::NoSort);
    std::sort(names.begin(), names.end(), Library::pyLess);
    return names;
}

// Something already sits at this path (a dangling link included): never write over it.
bool taken(const QString &path) {
    const QFileInfo fi(path);
    return fi.exists() || fi.isSymLink();
}

// The keys (Library::norm) of the songs already in the book.
QSet<QString> known() {
    QSet<QString> out;
    Library::Db db;
    QSqlQuery q(db.handle());
    if (db.isOpen() && q.exec("SELECT title, artist FROM songs"))
        while (q.next())
            out.insert(Library::norm(q.value(0).toString(), q.value(1).toString()));
    return out;
}

QString songKey(const QString &name) {
    const auto [title, artist] = Library::splitName(name);
    return Library::norm(title, artist);
}

// True when this song is already in dest, or in the book under another file name.
bool exists(const Group &g, const QString &dest, const QSet<QString> &book) {
    if (g.dir)
        return QFileInfo::exists(join(dest, g.name));
    const QString want = g.name.toLower();
    for (const QString &n : listing(dest))
        if (Library::stem(n).toLower() == want)
            return true;
    const QString key = songKey(g.name);
    return !key.isEmpty() && book.contains(key);
}

// shutil.copy2: the file and its modification time.
void copyFile(const QString &from, const QString &to) {
    if (!QFile::copy(from, to))
        fail(QString("cannot copy %1 to %2").arg(from, to));
    QFile out(to);
    if (out.open(QIODevice::ReadWrite))
        out.setFileTime(QFileInfo(from).lastModified(), QFileDevice::FileModificationTime);
}

// shutil.copytree: links are followed, every file copied.
void copyTree(const QString &from, const QString &to) {
    if (!QDir().mkpath(to))
        fail("cannot create " + to);
    for (const QString &n : listing(from)) {
        const QString src = join(from, n), dst = join(to, n);
        if (QFileInfo(src).isDir())
            copyTree(src, dst);
        else
            copyFile(src, dst);
    }
}

// shutil.move: a rename, or a copy and delete across file systems.
void move(const QString &from, const QString &to, bool dir) {
    if (dir) {
        if (QDir().rename(from, to))
            return;
        copyTree(from, to);
        if (!QDir(from).removeRecursively())
            fail("cannot remove " + from);
    } else if (!QFile::rename(from, to)) { // QFile copies across file systems itself
        fail(QString("cannot move %1 to %2").arg(from, to));
    }
}

QPair<QString, QString> lookup(const QString &artist, const QString &title, const QString &file) {
    const double dur = Lrclib::length(file);
    return g_finder ? g_finder(artist, title, dur) : Lrclib::find(artist, title, dur);
}

} // namespace

void setFinder(Finder f) { g_finder = std::move(f); }

QPair<QString, QString> tags(const QString &path) {
    const Proc::Result r = Proc::run({"ffprobe", "-v", "error", "-show_entries", "format_tags=artist,title", "-of", "json", path});
    const QJsonObject tagObject =
        QJsonDocument::fromJson(r.out).object().value("format").toObject().value("tags").toObject();
    QHash<QString, QString> t;
    for (auto it = tagObject.begin(); it != tagObject.end(); ++it)
        t.insert(it.key().toLower(), it.value().toString());
    return {t.value("artist"), t.value("title")};
}

QString targetName(const QString &stem, const QString &path) {
    const QString name = Library::cleanStem(stem);
    if (name.contains(" - "))
        return name;
    const auto [artist, title] = tags(path);
    return !artist.isEmpty() && !title.isEmpty() ? Library::cleanStem(artist + " - " + title) : QString();
}

QList<Group> plan(const QString &inboxPath, QStringList *skipped) {
    const QString inbox = normalPath(inboxPath);
    const QFileInfo info(inbox);
    if (!info.exists())
        fail(inbox + ": no such folder");
    if (!info.isDir())
        fail(inbox + ": not a folder");
    if (!info.isReadable() || !info.isExecutable())
        fail(inbox + ": permission denied");
    QList<Group> groups;
    QStringList keys; // song keys in first-seen order (a Python dict)
    QHash<QString, QStringList> byName;
    for (const QString &n : listing(inbox)) {
        const QString p = join(inbox, n);
        const QFileInfo fi(p);
        const QString ext = Library::suffix(n).toLower();
        if (fi.isDir() && QFileInfo::exists(join(p, "song.ini"))) {
            const auto ini = Lyrics::parseIni(Library::readText(join(p, "song.ini")));
            const QString artist = ini.value("artist"), title = ini.value("name");
            const QString name = !artist.isEmpty() && !title.isEmpty() ? Library::cleanStem(artist + " - " + title)
                                                                       : Library::cleanStem(n);
            // lyrics are inside the chart
            const bool has = QFileInfo::exists(join(p, "notes.mid")) || QFileInfo::exists(join(p, "notes.chart"));
            groups.append({name, {p}, true, has, "chorus"});
        } else if (fi.isFile() && (isSong(ext) || ext == Lrc)) {
            const QString key = Library::cleanStem(Library::stem(n)).toLower(); // also pairs 'X (lyrics).lrc'
            if (!byName.contains(key))
                keys << key;
            byName[key] << p;
        }
    }
    for (const QString &key : keys) {
        QStringList main, lrcs;
        bool cdg = false;
        for (const QString &f : byName.value(key)) {
            const QString ext = Library::suffix(Library::fileName(f)).toLower();
            if (ext == Lrc) {
                lrcs << f;
            } else {
                main << f;
                cdg = cdg || ext == ".cdg";
            }
        }
        if (main.isEmpty())
            continue; // a lone .lrc
        const QString name = targetName(Library::stem(Library::fileName(main.first())), main.first());
        if (name.isEmpty()) {
            if (skipped)
                skipped->append(main.first());
            continue;
        }
        const QString kind = cdg ? "cdg" : "song";
        groups.append({name, main + lrcs, false, kind == "cdg" || !lrcs.isEmpty(), kind});
    }
    return groups;
}

QStringList importGroups(const QList<Group> &groups, const QString &destPath, bool copy, bool fetchLyrics,
                         QJsonObject *cfg, const std::function<void(const QString &)> &say) {
    Q_UNUSED(cfg)
    auto tell = [&](const QString &line) {
        if (say)
            say(line);
    };
    const QString dest = normalPath(destPath);
    if (!QDir().mkpath(dest))
        fail("cannot create " + dest);
    QSet<QString> book = known();
    QStringList done;
    for (const Group &g : groups) {
        if (exists(g, dest, book)) {
            tell("skip (already in library): " + g.name);
            continue;
        }
        bool wrote = false, haveLrc = g.hasLrc;
        for (const QString &f : g.files) {
            const QString ext = Library::suffix(Library::fileName(f)).toLower();
            const QString out = join(dest, g.dir ? g.name : g.name + ext);
            if (taken(out)) {
                tell("skip (already in library): " + Library::fileName(out));
                continue;
            }
            if (g.dir && copy)
                copyTree(f, out);
            else if (copy)
                copyFile(f, out);
            else
                move(f, out, g.dir);
            wrote = true;
            if (!g.dir && fetchLyrics && !haveLrc && g.kind == "song"
                && (Library::audioExts().contains(ext) || Library::videoExts().contains(ext))) {
                const auto [title, artist] = Library::splitName(g.name);
                const auto [text, info] = lookup(artist, title, out);
                if (!text.isEmpty()) {
                    QString error;
                    if (!Library::writeLrc(Library::lrcTarget(out), text, &error))
                        fail(QString("cannot write %1: %2").arg(Library::lrcTarget(out), error));
                    haveLrc = true; // every format of this song shares the one .lrc
                }
                tell(QString("  %1: lyrics %2").arg(g.name, text.isEmpty() ? info : "saved (" + info + ")"));
            }
        }
        if (wrote) {
            done << g.name;
            book.insert(songKey(g.name));
        }
    }
    return done;
}

bool ensureFolder(QJsonObject &cfg, const QString &destPath, const QString &lang, const QString &country) {
    const QString dest = normalPath(destPath);
    QJsonArray folders = cfg.value("folders").toArray();
    qint64 top = 0;
    for (const QJsonValue &v : folders) {
        const QJsonObject f = v.toObject();
        const QString root = normalPath(f.value("path").toString());
        const bool covers = !root.isEmpty() // a blank entry covers nothing
                            && (dest == root || dest.startsWith(root == "/" ? root : root + "/"));
        if (covers)
            return false;
        const QJsonValue start = f.value("start");
        top = std::max(top, start.isString() ? start.toString().toLongLong() : qint64(start.toDouble()));
    }
    const qint64 start = std::max<qint64>(top / 10000 * 10000 + 10000, 10000);
    folders.append(QJsonObject{{"path", dest}, {"start", start}, {"lang", lang}, {"country", country}});
    cfg.insert("folders", folders);
    QString error;
    if (!Config::save(cfg, &error))
        qWarning("import: cannot save the settings: %s", qPrintable(error));
    return true;
}

QString defaultDest(const QJsonObject &cfg) {
    const QJsonArray folders = cfg.value("folders").toArray();
    if (!folders.isEmpty())
        return normalPath(folders.first().toObject().value("path").toString());
    return QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/Karaoke";
}

} // namespace Importer
