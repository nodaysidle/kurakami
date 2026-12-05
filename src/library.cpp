#include "library.h"

#include <QAtomicInteger>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <algorithm>
#include <sys/stat.h>

#include "lyrics.h"
#include "paths.h"

namespace Library {

namespace {

const QSet<QString> Audio{".mp3", ".wav", ".flac", ".ogg", ".m4a", ".opus"};
const QSet<QString> Video{".mp4", ".mkv", ".webm", ".m4v"};
const QSet<QString> Midi{".mid", ".midi", ".kar"};
// The best format wins when de-duplicating.
int prio(const QString &kind) {
    static const QHash<QString, int> p{{"video", 1}, {"cdg", 2}, {"chorus", 3}, {"midi", 4}, {"audio", 5}};
    return p.value(kind, 5);
}

const QStringList Schema{
    "CREATE TABLE IF NOT EXISTS songs("
    " id INTEGER PRIMARY KEY, number INTEGER UNIQUE, path TEXT UNIQUE, root TEXT, kind TEXT,"
    " title TEXT, artist TEXT, lang TEXT, country TEXT, nkey TEXT, prio INT,"
    " lyrics TEXT, size INT, mtime REAL)",
    "CREATE INDEX IF NOT EXISTS songs_nkey ON songs(nkey)",
    "CREATE INDEX IF NOT EXISTS songs_root ON songs(root, number)",
};

// Python's str.split(): runs of whitespace, ends trimmed.
QStringList pySplit(const QString &s) {
    static const QRegularExpression ws("\\s+", QRegularExpression::UseUnicodePropertiesOption);
    return s.split(ws, Qt::SkipEmptyParts);
}

QString joinPath(const QString &dir, const QString &name) {
    return dir.endsWith('/') ? dir + name : dir + "/" + name;
}

// Python's str.isupper(): some cased character, none of them lower or title case.
bool isUpper(const QString &s) {
    bool cased = false;
    for (const QChar c : s) {
        if (c.isLower() || c.isTitleCase())
            return false;
        if (c.isUpper())
            cased = true;
    }
    return cased;
}

// Python's str.title().
QString title(const QString &s) {
    QString out;
    out.reserve(s.size());
    bool previousCased = false;
    for (const QChar c : s) {
        if (c.isUpper() || c.isTitleCase()) {
            out.append(previousCased ? c.toLower() : c);
            previousCased = true;
        } else if (c.isLower()) {
            out.append(previousCased ? c : c.toTitleCase());
            previousCased = true;
        } else {
            out.append(c);
            previousCased = false;
        }
    }
    return out;
}

QRegularExpression re(const QString &pattern, bool ignoreCase = false) {
    QRegularExpression::PatternOptions options = QRegularExpression::UseUnicodePropertiesOption;
    if (ignoreCase)
        options |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(pattern, options);
}

struct Stat {
    std::optional<qint64> size;
    std::optional<double> mtime;
};
// os.stat(): follows links; st_mtime as Python computes it, so values the
// Python app stored compare equal.
Stat statFile(const QString &path) {
    struct stat st;
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
        return {};
    return {qint64(st.st_size), double(st.st_mtim.tv_sec) + double(st.st_mtim.tv_nsec) * 1e-9};
}

QVariant opt(const std::optional<qint64> &v) { return v ? QVariant(*v) : QVariant(QMetaType::fromType<qint64>()); }
QVariant opt(const std::optional<double> &v) { return v ? QVariant(*v) : QVariant(QMetaType::fromType<double>()); }

QVariantMap rowMap(const QSqlQuery &q) {
    QVariantMap row;
    const QSqlRecord rec = q.record();
    for (int i = 0; i < rec.count(); ++i)
        if (rec.fieldName(i) != "rn")
            row.insert(rec.fieldName(i), q.value(i));
    return row;
}

bool exec(QSqlQuery &q, const QVariantList &args = {}) {
    for (int i = 0; i < args.size(); ++i)
        q.bindValue(i, args[i]);
    if (q.exec())
        return true;
    qWarning("song book: %s", qPrintable(q.lastError().text()));
    return false;
}

void walkDir(const QString &dp, QList<Item> &out) {
    const QFileInfoList entries =
        QDir(dp).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::NoSort);
    QStringList files, dirs;
    for (const QFileInfo &e : entries)
        (e.isDir() ? dirs : files).append(e.fileName());
    std::sort(files.begin(), files.end(), pyLess);
    std::sort(dirs.begin(), dirs.end(), pyLess);
    QHash<QString, QString> low;
    for (const QString &f : files)
        low.insert(f.toLower(), f);
    if (low.contains("song.ini")) { // a Chorus (Clone Hero) song folder: one song, don't look inside
        bool ok = false;
        const QString text = readText(joinPath(dp, low.value("song.ini")), &ok);
        const auto ini = ok ? Lyrics::parseIni(text) : QHash<QString, QString>();
        const auto [t, a] = splitName(fileName(dp));
        const QString name = ini.value("name"), artist = ini.value("artist");
        out.append({dp, "chorus", name.isEmpty() ? t : name, artist.isEmpty() ? a : artist});
        return;
    }
    QSet<QString> cdgStems;
    for (const QString &f : files)
        if (f.toLower().endsWith(".cdg"))
            cdgStems.insert(stem(f).toLower());
    for (const QString &f : files) {
        const QString s = stem(f), ext = suffix(f).toLower();
        QString kind;
        if (ext == ".cdg") {
            for (const QString &g : files)
                if (stem(g).toLower() == s.toLower() && Audio.contains(suffix(g).toLower()))
                    kind = "cdg";
        } else if (Audio.contains(ext)) {
            kind = cdgStems.contains(s.toLower()) ? QString() : "audio";
        } else if (Midi.contains(ext)) {
            kind = "midi";
        } else if (Video.contains(ext)) {
            kind = "video";
        }
        if (!kind.isEmpty()) {
            const auto [t, a] = splitName(s);
            out.append({joinPath(dp, f), kind, t, a});
        }
    }
    for (const QString &d : dirs) { // os.walk never follows a link to a folder
        const QString next = joinPath(dp, d);
        if (!QFileInfo(next).isSymLink())
            walkDir(next, out);
    }
}

struct Row { // one scanned file, as scan() writes it
    QString path, root, kind, title, artist, lang, country, nkey, lyrics;
    int prio = 5;
    std::optional<qint64> size;
    std::optional<double> mtime;
    qint64 start = 1;
    int take = -1; // index into `gone` of the row it takes over
};

struct OldRow {
    qint64 id;
    QString path, root, nkey, kind;
    std::optional<qint64> size;
    std::optional<double> mtime;
};

QList<Row> listing(const QJsonObject &cfg, const std::function<void(int)> &progress) {
    QList<Row> items;
    QHash<QString, QString> cache;
    for (const QJsonValue &fv : cfg.value("folders").toArray()) {
        const QJsonObject fo = fv.toObject();
        const QString root = fo.value("path").toString();
        if (root.isEmpty())
            continue;
        const qint64 start = fo.value("start").toInteger() ? fo.value("start").toInteger() : 1;
        for (const Item &it : walk(root)) {
            const QString key = it.path + "\n" + it.kind;
            if (!cache.contains(key))
                cache.insert(key, lyricsStatus(it.path, it.kind));
            const Stat st = statFile(it.path);
            const QString nkey = norm(it.title, it.artist);
            items.append({it.path, root, it.kind, it.title, it.artist, fo.value("lang").toString(),
                          fo.value("country").toString(), nkey.isEmpty() ? it.path : nkey, cache.value(key),
                          prio(it.kind), st.size, st.mtime, start});
            if (progress && items.size() % 50 == 0)
                progress(int(items.size()));
        }
    }
    // The same file can sit in two folders: first place, last values (a Python dict).
    QHash<QString, int> at;
    QList<Row> unique;
    for (const Row &r : items) {
        if (at.contains(r.path))
            unique[at.value(r.path)] = r;
        else {
            at.insert(r.path, int(unique.size()));
            unique.append(r);
        }
    }
    return unique;
}

// Give vanished rows to new paths of the same root: identical (size, mtime),
// else the same nkey and kind when both sides have exactly one.
void renames(QList<Row> &items, const QList<int> &fresh, const QList<OldRow> &gone) {
    auto fileKey = [](const QString &root, qint64 size, double mtime) {
        return root + "\n" + QString::number(size) + "\n" + QString::number(mtime, 'g', 17);
    };
    auto nameKey = [](const QString &root, const QString &nkey, const QString &kind) {
        return root + "\n" + nkey + "\n" + kind;
    };
    QHash<QString, QList<int>> byFile, byKey, newKey;
    for (int i = 0; i < gone.size(); ++i) {
        const OldRow &r = gone[i];
        if (r.size && r.mtime)
            byFile[fileKey(r.root, *r.size, *r.mtime)].append(i);
        byKey[nameKey(r.root, r.nkey, r.kind)].append(i);
    }
    for (const int k : fresh)
        newKey[nameKey(items[k].root, items[k].nkey, items[k].kind)].append(k);
    for (const int k : fresh) {
        Row &it = items[k];
        const QString key = nameKey(it.root, it.nkey, it.kind);
        int r = -1;
        if (it.size && it.mtime) {
            QList<int> &cand = byFile[fileKey(it.root, *it.size, *it.mtime)];
            if (!cand.isEmpty())
                r = cand.takeFirst();
        }
        if (r < 0 && newKey.value(key).size() == 1 && byKey.value(key).size() == 1) {
            r = byKey[key].takeFirst();
            if (gone[r].size && gone[r].mtime)
                byFile[fileKey(gone[r].root, *gone[r].size, *gone[r].mtime)].removeOne(r);
        }
        if (r >= 0) {
            byKey[nameKey(gone[r].root, gone[r].nkey, gone[r].kind)].removeOne(r);
            it.take = r;
        }
    }
}

qint64 nextNumber(QSqlDatabase &db, const QString &root, qint64 start) {
    QSqlQuery q(db);
    q.prepare("SELECT MAX(number) FROM songs WHERE root=?");
    exec(q, {root});
    const qint64 max = q.next() && !q.value(0).isNull() ? q.value(0).toLongLong() : 0;
    qint64 n = std::max(start, (max ? max : start - 1) + 1);
    QSqlQuery taken(db);
    taken.prepare("SELECT 1 FROM songs WHERE number=?");
    for (;; ++n) {
        exec(taken, {n});
        if (!taken.next())
            return n;
    }
}

} // namespace

// Python sorts strings by code point; UTF-16 order differs only between
// surrogates and U+E000..U+FFFF, so shift those two ranges.
bool pyLess(const QString &a, const QString &b) {
    const int n = int(std::min(a.size(), b.size()));
    for (int i = 0; i < n; ++i) {
        char16_t x = a.at(i).unicode(), y = b.at(i).unicode();
        if (x == y)
            continue;
        auto key = [](char16_t c) { return c >= 0xD800 ? (c >= 0xE000 ? c - 0x800 : c + 0x2000) : int(c); };
        return key(x) < key(y);
    }
    return a.size() < b.size();
}

const QSet<QString> &audioExts() { return Audio; }
const QSet<QString> &videoExts() { return Video; }
const QSet<QString> &midiExts() { return Midi; }

const QRegularExpression &trailJunk() {
    static const QRegularExpression trail = re(
        "\\s+(official\\s+(music\\s+)?(video|audio|visuali[sz]er|lyric\\s+video)|(lyrics?|lyric)\\s+video|video\\s+ufficiale|audio\\s+ufficiale|videoclip)\\s*$", true);
    return trail;
}

// ================================================================ Db

Db::Db() {
    static QAtomicInteger<quint64> counter;
    m_name = QString("kurakami-library-%1").arg(counter.fetchAndAddRelaxed(1));
    m_db = QSqlDatabase::addDatabase("QSQLITE", m_name);
    QDir().mkpath(Paths::dataDir());
    m_db.setDatabaseName(Paths::dbFile());
    m_db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=30000");
    if (!m_db.open()) {
        m_error = m_db.lastError().text();
        qWarning("song book: cannot open %s: %s", qPrintable(Paths::dbFile()), qPrintable(m_error));
        return;
    }
    QSqlQuery q(m_db);
    for (const QString &statement : Schema)
        q.exec(statement);
    // Song books from older versions get the newer columns.
    QSet<QString> have;
    q.exec("PRAGMA table_info(songs)");
    while (q.next())
        have.insert(q.value(1).toString());
    for (const auto &[col, type] : {std::pair{"lyrics", "TEXT"}, {"size", "INT"}, {"mtime", "REAL"}})
        if (!have.contains(col))
            q.exec(QString("ALTER TABLE songs ADD COLUMN %1 %2").arg(col, type)); // may lose a race: harmless
}

Db::~Db() {
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_name);
}

// ================================================================ names

QString fileName(const QString &path) {
    QString p = path;
    while (p.size() > 1 && p.endsWith('/'))
        p.chop(1);
    return p.mid(p.lastIndexOf('/') + 1);
}

QString suffix(const QString &name) {
    int lead = 0;
    while (lead < name.size() && name.at(lead) == '.')
        ++lead;
    const int dot = int(name.lastIndexOf('.'));
    return dot >= lead ? name.mid(dot) : QString();
}

QString stem(const QString &name) {
    return name.left(name.size() - suffix(name).size());
}

QString norm(const QString &title, const QString &artist) {
    static const QRegularExpression brackets("[\\(\\[].*?[\\)\\]]");
    const QString s = QString(artist + " " + title).toLower().remove(brackets);
    QString out;
    for (const char32_t c : s.toUcs4()) {
        const auto cat = QChar::category(c);
        const bool word = c == '_' || (cat >= QChar::Number_DecimalDigit && cat <= QChar::Number_Other)
                          || (cat >= QChar::Letter_Uppercase && cat <= QChar::Letter_Other);
        if (word)
            out += QString::fromUcs4(&c, 1);
    }
    return out;
}

QString cleanStem(const QString &input) {
    static const QRegularExpression ytId = re("\\s*\\[[\\w-]{11}\\]$");
    static const QRegularExpression junk = re(
        "\\s*[\\(\\[][^\\)\\]]*\\b(official|video|audio|lyrics?|visuali[sz]er|hd|hq|4k|karaoke|sanremo|clip|mv)\\b[^\\)\\]]*[\\)\\]]", true);
    const QRegularExpression &trail = trailJunk();
    static const QRegularExpression topic = re("\\s*-\\s*Topic$");
    static const QRegularExpression dash = re("\\s+[–—|]\\s+");
    static const QRegularExpression quoted = re("^(.+?)\\s+['\"‘“«](.+)['\"’”»]$");
    static const QRegularExpression badChars("[/\\\\:*?\"<>|]");
    QString s = input;
    s.remove(ytId);
    s.replace('_', ' ');
    s.remove(junk);
    s.remove(trail);
    s.remove(topic);
    s.replace(dash, " - ");
    if (!s.contains(" - ")) // "Artist 'Title'", "Artist “Title”"
        s = s.trimmed().replace(quoted, "\\1 - \\2");
    s.remove(badChars);
    s = pySplit(s).join(' ');
    QStringList parts = s.split(" - ");
    for (QString &p : parts)
        if (isUpper(p) && p.size() > 3)
            p = title(p);
    return parts.join(" - ");
}

QPair<QString, QString> splitName(const QString &input) {
    static const QRegularExpression feat = re(
        "\\s*[\\(\\[]?\\s*(?<![A-Za-z])(feat\\.|featuring|ft\\.)\\s+(.+?)\\s*[\\)\\]]?\\s*$", true);
    const QString s = pySplit(QString(input).replace('_', ' ')).join(' ');
    QStringList parts = s.split(" - ");
    for (QString &p : parts)
        p = p.trimmed();
    if (parts.size() >= 3 && parts[0].size() <= 12
        && std::any_of(parts[0].begin(), parts[0].end(), [](QChar c) { return c.isDigit(); }))
        parts.removeFirst(); // a disc code: "SC1234-05 - Artist - Title"
    QString t, a;
    if (parts.size() >= 2) {
        t = parts.mid(1).join(" - ");
        a = parts[0];
    } else {
        t = s;
    }
    const auto m = feat.match(t);
    if (m.hasMatch() && !a.isEmpty() && !t.left(m.capturedStart()).trimmed().isEmpty()) {
        a = a + " " + m.captured(1).toLower() + " " + m.captured(2);
        t = t.left(m.capturedStart()).trimmed();
    }
    return {t.trimmed(), a.trimmed()};
}

QList<Item> walk(const QString &root) {
    QList<Item> out;
    if (QFileInfo(root).isDir())
        walkDir(root, out);
    return out;
}

// ================================================================ lyrics files

QString readText(const QString &path, bool *ok) {
    QFile file(path);
    const bool opened = file.open(QIODevice::ReadOnly);
    if (ok)
        *ok = opened;
    return opened ? QString::fromUtf8(file.readAll()) : QString();
}

QString lrcFor(const QString &songPath) {
    const QFileInfo p(songPath);
    if (p.isDir() || QFileInfo(joinPath(songPath, "song.ini")).isFile())
        return {};
    const QString name = fileName(songPath);
    if (name.isEmpty() || name == "/")
        return {};
    const QString dir = songPath.left(songPath.size() - name.size());
    const QString exact = dir + stem(name) + ".lrc";
    if (QFileInfo(exact).isFile())
        return exact;
    const QString want = stem(name).toLower() + ".lrc";
    QStringList names = QDir(dir.isEmpty() ? "." : dir).entryList(QDir::Files | QDir::Hidden | QDir::System, QDir::NoSort);
    std::sort(names.begin(), names.end(), pyLess);
    for (const QString &f : names)
        if (f.toLower() == want && QFileInfo(dir + f).isFile())
            return dir + f;
    return {};
}

QString lrcTarget(const QString &songPath) {
    const QString name = fileName(songPath);
    return songPath.left(songPath.size() - name.size()) + stem(name) + ".lrc";
}

QString lyricsStatus(const QString &path, const QString &kind) {
    if (kind == "cdg")
        return "cdg";
    if (kind == "midi")
        return "embedded";
    if (kind == "chorus") {
        const QStringList names = QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        for (const QString &n : names)
            if (n.toLower() == "notes.mid" || n.toLower() == "notes.chart")
                return "embedded";
        return "none";
    }
    const QString f = lrcFor(path);
    if (f.isEmpty())
        return "none";
    bool ok = false;
    const QString text = readText(f, &ok);
    if (!ok)
        return "none";
    return Lyrics::lrcIsSuspect(text) ? "suspect" : Lyrics::lrcKind(text);
}

bool writeLrc(const QString &path, const QString &text, QString *error) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(text.toUtf8());
        if (file.commit())
            return true;
    }
    if (error)
        *error = file.errorString();
    return false;
}

// ================================================================ scan

int scan(const QJsonObject &cfg, bool rebuild, const std::function<void(int)> &progress,
         const std::function<void(const QString &, const QString &)> &renamed, QString *error) {
    Db db;
    if (!db.isOpen()) {
        if (error) *error = db.error();
        return -1;
    }
    QSqlDatabase &h = db.handle();
    h.transaction();
    QSqlQuery q(h);
    if (rebuild)
        q.exec("DELETE FROM songs");
    QHash<QString, OldRow> old;
    QStringList oldOrder;
    q.exec("SELECT id, path, root, nkey, kind, size, mtime FROM songs");
    while (q.next()) {
        OldRow r{q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                 q.value(4).toString(), {}, {}};
        if (!q.value(5).isNull()) r.size = q.value(5).toLongLong();
        if (!q.value(6).isNull()) r.mtime = q.value(6).toDouble();
        old.insert(r.path, r);
        oldOrder.append(r.path);
    }
    QList<Row> items = listing(cfg, progress);
    QSet<QString> seen;
    for (const Row &it : items)
        seen.insert(it.path);
    QList<OldRow> gone;
    for (const QString &p : oldOrder)
        if (!seen.contains(p))
            gone.append(old.value(p));
    QList<int> fresh;
    for (int k = 0; k < items.size(); ++k)
        if (!old.contains(items[k].path))
            fresh.append(k);
    renames(items, fresh, gone);

    QList<QPair<QString, QString>> moved;
    QSet<qint64> kept;
    QSqlQuery update(h), take(h), insert(h);
    update.prepare("UPDATE songs SET root=?,kind=?,title=?,artist=?,lang=?,country=?,nkey=?,prio=?,"
                   "lyrics=?,size=?,mtime=? WHERE path=?");
    take.prepare("UPDATE songs SET path=?,root=?,kind=?,title=?,artist=?,lang=?,country=?,nkey=?,prio=?,"
                 "lyrics=?,size=?,mtime=? WHERE id=?");
    insert.prepare("INSERT INTO songs(number,path,root,kind,title,artist,lang,country,nkey,prio,lyrics,size,mtime)"
                   " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)");
    bool ok = true;
    for (const Row &it : items) {
        const QVariantList vals{it.root, it.kind, it.title, it.artist, it.lang, it.country, it.nkey, it.prio,
                                it.lyrics, opt(it.size), opt(it.mtime)};
        if (old.contains(it.path)) {
            ok = exec(update, vals + QVariantList{it.path}) && ok;
        } else if (it.take >= 0) {
            const OldRow &r = gone[it.take];
            ok = exec(take, QVariantList{it.path} + vals + QVariantList{r.id}) && ok;
            moved.append({r.path, it.path});
            kept.insert(r.id);
        } else {
            ok = exec(insert, QVariantList{nextNumber(h, it.root, it.start), it.path} + vals) && ok;
        }
    }
    QSqlQuery remove(h);
    remove.prepare("DELETE FROM songs WHERE id=?");
    for (const OldRow &r : gone)
        if (!kept.contains(r.id))
            ok = exec(remove, {r.id}) && ok;
    if (!ok || !h.commit()) {
        h.rollback();
        if (error) *error = "could not write the song book: " + h.lastError().text();
        return -1;
    }
    if (renamed)
        for (const auto &[from, to] : moved) // the caller moves anything keyed by the old path
            renamed(from, to);
    return int(items.size());
}

QString refresh(const QString &path) {
    Db db;
    QSqlQuery q(db.handle());
    q.prepare("SELECT kind FROM songs WHERE path=?");
    if (!exec(q, {path}) || !q.next())
        return {};
    const QString status = lyricsStatus(path, q.value(0).toString());
    const Stat st = statFile(path);
    QSqlQuery u(db.handle());
    if (!st.size) {
        u.prepare("UPDATE songs SET lyrics=? WHERE path=?");
        exec(u, {status, path});
    } else {
        u.prepare("UPDATE songs SET lyrics=?,size=?,mtime=? WHERE path=?");
        exec(u, {status, opt(st.size), opt(st.mtime), path});
    }
    return status;
}

// ================================================================ queries

QPair<QVariantList, bool> query(const Query &request) {
    QStringList where;
    QVariantList args;
    const QString text = request.text.trimmed();
    const bool digits = !text.isEmpty() && std::all_of(text.begin(), text.end(), [](QChar c) { return c.isDigit(); });
    if (digits) {
        where << "number LIKE ?";
        args << text + "%";
    } else {
        for (const QString &w : pySplit(text.toLower())) {
            where << "(lower(title) LIKE ? OR lower(artist) LIKE ?)";
            args << "%" + w + "%" << "%" + w + "%";
        }
    }
    for (const auto &[col, vals] : {std::pair{QString("lang"), request.langs}, {QString("country"), request.countries}}) {
        if (vals.isEmpty()) // songs with no label are never hidden
            continue;
        where << QString("(%1='' OR %1 IN (%2))").arg(col, QStringList(vals.size(), "?").join(','));
        for (const QString &v : vals)
            args << v;
    }
    if (request.missing)
        where << "lyrics IN ('none','suspect')";
    if (request.fromNumber) {
        where << "number >= ?";
        args << *request.fromNumber;
    }
    const QString w = where.isEmpty() ? QString() : "WHERE " + where.join(" AND ");
    const QString inner = request.dedupe
        ? QString("SELECT *, ROW_NUMBER() OVER (PARTITION BY nkey ORDER BY prio, number) rn FROM songs %1").arg(w)
        : QString("SELECT *, 1 rn FROM songs %1").arg(w);
    const QString order = digits || request.byNumber ? "number" : "artist COLLATE NOCASE, title COLLATE NOCASE";
    Db db;
    QSqlQuery q(db.handle());
    q.prepare(QString("SELECT * FROM (%1) WHERE rn=1 ORDER BY %2 LIMIT ? OFFSET ?").arg(inner, order));
    exec(q, args + QVariantList{request.limit + 1, request.offset});
    QVariantList rows;
    while (q.next())
        rows.append(rowMap(q));
    const bool more = rows.size() > request.limit;
    if (more)
        rows = rows.mid(0, request.limit);
    return {rows, more};
}

static QVariantMap one(const char *sql, qint64 value) {
    Db db;
    QSqlQuery q(db.handle());
    q.prepare(sql);
    return exec(q, {value}) && q.next() ? rowMap(q) : QVariantMap();
}

QVariantMap get(qint64 id) { return one("SELECT * FROM songs WHERE id=?", id); }
QVariantMap byNumber(qint64 number) { return one("SELECT * FROM songs WHERE number=?", number); }

QVariantMap facets() {
    Db db;
    QVariantMap out;
    QSqlQuery q(db.handle());
    for (const QString c : {"lang", "country"}) {
        QStringList values;
        q.exec(QString("SELECT DISTINCT %1 FROM songs WHERE %1!='' ORDER BY 1").arg(c));
        while (q.next())
            values << q.value(0).toString();
        out.insert(c, values);
    }
    q.exec("SELECT COUNT(*) FROM songs");
    out.insert("total", q.next() ? q.value(0).toLongLong() : 0);
    q.exec("SELECT COUNT(*) FROM songs WHERE lyrics IN ('none','suspect')");
    out.insert("missing", q.next() ? q.value(0).toLongLong() : 0);
    return out;
}

} // namespace Library
