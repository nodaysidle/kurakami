#include "backend.h"

#include <QDir>
#include <QDirIterator>
#include <QEventLoopLocker>
#include <QFileInfo>
#include <QJsonArray>
#include <QSaveFile>

#include <memory>

#include "config.h"
#include "doctor.h"
#include "importer.h"
#include "lrclib.h"
#include "whisper.h"
#include "lyrics.h"
#include "paths.h"

namespace {
QStringList strings(const QJsonValue &v) {
    QStringList out;
    for (const QJsonValue &x : v.toArray())
        out << x.toString();
    return out;
}
}

// What the settings narrow both lists to: languages, countries, duplicates.
static Library::Query filters(const QJsonObject &cfg) {
    Library::Query q;
    q.langs = strings(cfg.value("lang_filter"));
    q.countries = strings(cfg.value("country_filter"));
    q.dedupe = cfg.value("dedupe").toBool();
    return q;
}

Backend::Backend(const QString &languageFile, QObject *parent)
    : QObject(parent), m_languageFile(languageFile), m_cfg(Config::load()), m_engine(&m_cfg, [this] { saveConfig(); }),
      m_book(true, [this] { return filters(m_cfg); }),
      m_songs(false, [this] { return filters(m_cfg); }) {
    // Scans, searches, imports and checks each run on a worker; a scan and a
    // search must not wait for each other.
    m_pool.setMaxThreadCount(4);
    writeLanguage();
    migrateOffsets();

    // A sync change rewrote a song's .lrc: its row in the book changes.
    connect(&m_engine, &Engine::lyricsWritten, this, [this](const QString &path) {
        const QString status = Library::refresh(path);
        m_book.refreshPath(path, status);
        m_songs.refreshPath(path, status);
    });

    // Songs landing in a folder, or leaving it, rescan the book a moment
    // later (a copy of many files touches the folder many times).
    m_watchDebounce.setSingleShot(true);
    m_watchDebounce.setInterval(3000);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_watchDebounce.start(); });
    connect(&m_watchDebounce, &QTimer::timeout, this, [this] { startScan(false); });

    refreshFacets();
    m_book.reload();
    m_songs.reload();
    startScan(false); // songs added while the app was closed
    checkWhisper();
}

Backend::~Backend() {
    m_engine.quit();
    m_pool.waitForDone();
}

void Backend::saveConfig() {
    QString error;
    if (!Config::save(m_cfg, &error))
        qCritical("could not save the config: %s", qPrintable(error));
    emit configChanged();
}

QVariantMap Backend::config() const {
    QVariantMap out = m_cfg.toVariantMap();
    out.remove("token");
    return out;
}

void Backend::writeLanguage() {
    if (m_languageFile.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_languageFile).absolutePath());
    QSaveFile f(m_languageFile);
    f.setDirectWriteFallback(false);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(lang().toUtf8() + "\n");
        if (!f.commit())
            qWarning("could not write %s", qPrintable(m_languageFile));
    }
}

// Offsets of songs that have an .lrc move into it as the standard [offset:]
// tag, once: then they survive renames and other players read them.
void Backend::migrateOffsets() {
    QJsonObject offsets = m_cfg.value("offsets").toObject();
    bool changed = false;
    for (const QString &path : offsets.keys()) {
        const QString lrc = Library::lrcFor(path);
        if (lrc.isEmpty())
            continue; // MIDI, KAR, Chorus and CD+G keep the config's offset
        const double seconds = offsets.value(path).toDouble();
        bool ok = false;
        const QString text = Library::readText(lrc, &ok);
        QString error;
        if (seconds != 0.0 && !(ok && Library::writeLrc(lrc, Lyrics::lrcSetOffset(text, seconds), &error))) {
            qWarning("could not write %s: %s", qPrintable(lrc), qPrintable(error));
            continue;
        }
        if (seconds != 0.0)
            qInfo("lyric offset %+.2f s moved into %s", seconds, qPrintable(lrc));
        offsets.remove(path);
        changed = true;
    }
    if (changed) {
        m_cfg.insert("offsets", offsets);
        saveConfig();
    }
}

void Backend::refreshFacets() {
    m_facets = Library::facets();
    emit libraryChanged();
}

// ---------------------------------------------------------------- songs

QVariantMap Backend::songByNumber(qint64 number) const { return Library::byNumber(number); }

bool Backend::reserveNumber(qint64 number, bool top) {
    const QVariantMap song = Library::byNumber(number);
    if (song.isEmpty())
        return false;
    m_engine.reserve(song, top);
    return true;
}

bool Backend::reserveId(qint64 id, bool top) {
    const QVariantMap song = Library::get(id);
    if (song.isEmpty())
        return false;
    m_engine.reserve(song, top);
    return true;
}

// ---------------------------------------------------------------- settings

QString Backend::setConfig(const QString &key, const QVariant &value) {
    if (!Config::editable().contains(key))
        return key + ": not a setting";
    QString error;
    const std::optional<QJsonValue> coerced = Config::coerce(key, QJsonValue::fromVariant(value), &error);
    if (!coerced)
        return error;
    const QJsonValue v = *coerced;
    if (m_cfg.value(key) == v)
        return {};
    m_cfg.insert(key, v);
    saveConfig();
    if (key == "lang")
        writeLanguage();
    if (key == "lang_filter" || key == "country_filter" || key == "dedupe") {
        m_book.reload();
        m_songs.reload();
    }
    return {};
}

void Backend::toggleLangFilter(const QString &code) {
    QStringList langs = strings(m_cfg.value("lang_filter"));
    if (langs.contains(code))
        langs.removeAll(code);
    else
        langs << code;
    setConfig("lang_filter", langs);
}

QString Backend::addFolder(const QString &path, int start, const QString &lang, const QString &country) {
    QString p = path.trimmed();
    if (p.startsWith("~"))
        p = QDir::homePath() + p.mid(1);
    p = QDir::cleanPath(p);
    if (p.isEmpty() || !QFileInfo(p).isDir())
        return "notdir";
    QJsonArray folders;
    for (const QJsonValue &f : m_cfg.value("folders").toArray())
        if (f.toObject().value("path").toString() != p)
            folders.append(f);
    folders.append(QJsonObject{{"path", p}, {"start", std::max(1, start)}, {"lang", lang.trimmed()}, {"country", country.trimmed()}});
    m_cfg.insert("folders", folders);
    saveConfig();
    startScan(false);
    return {};
}

void Backend::removeFolder(const QString &path) {
    QJsonArray folders;
    for (const QJsonValue &f : m_cfg.value("folders").toArray())
        if (f.toObject().value("path").toString() != path)
            folders.append(f);
    m_cfg.insert("folders", folders);
    saveConfig();
    startScan(false);
}

QString Backend::displayPath(const QString &path) const {
    const QString full = Paths::expandUser(path);
    const QString home = QDir::homePath();
    if (full == home)
        return "~";
    return full.startsWith(home + "/") ? "~" + full.mid(home.size()) : full;
}

int Backend::nextStart() const {
    // The next ten thousand past every folder's start, like the web app did.
    qint64 top = 0;
    for (const QJsonValue &f : m_cfg.value("folders").toArray())
        top = std::max<qint64>(top, f.toObject().value("start").toInteger());
    return int(std::max<qint64>(10000, (top / 10000 + 1) * 10000));
}

// ---------------------------------------------------------------- scanning

void Backend::rescan() { startScan(false); }
void Backend::rebuild() { startScan(true); }

void Backend::startScan(bool rebuild) {
    if (m_scanning) { // the watcher and the Rescan button can both ask: once more after this one
        m_scanAgain = true;
        m_rebuildAgain = m_rebuildAgain || rebuild;
        return;
    }
    m_scanning = true;
    m_scanCount = 0;
    m_scanError.clear();
    emit scanChanged();
    const QJsonObject cfg = m_cfg;
    m_pool.start([this, cfg, rebuild] {
        QList<QPair<QString, QString>> renamed;
        QString error;
        int count = 0;
        try {
            count = Library::scan(
                cfg, rebuild,
                [this](int n) { QMetaObject::invokeMethod(this, [this, n] { m_scanCount = n; emit scanChanged(); }, Qt::QueuedConnection); },
                [&renamed](const QString &from, const QString &to) { renamed.append({from, to}); }, &error);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, count, error, renamed] { scanFinished(count, error, renamed); }, Qt::QueuedConnection);
    });
}

void Backend::scanFinished(int count, const QString &error, const QList<QPair<QString, QString>> &renamed) {
    m_scanning = false;
    m_scanCount = count;
    m_scanError = error;
    if (!error.isEmpty())
        qCritical("scan failed: %s", qPrintable(error));
    // A rename keeps the song's number; the config offset (songs without an
    // .lrc) goes with it.
    if (Config::moveOffsets(m_cfg, renamed))
        saveConfig();
    watchFolders();
    refreshFacets();
    m_book.reload();
    m_songs.reload();
    emit scanChanged();
    if (m_scanAgain) {
        const bool again = m_rebuildAgain;
        m_scanAgain = m_rebuildAgain = false;
        startScan(again);
    }
}

void Backend::watchFolders() {
    const QStringList old = m_watcher.directories();
    if (!old.isEmpty())
        m_watcher.removePaths(old);
    QStringList dirs;
    for (const QJsonValue &f : m_cfg.value("folders").toArray()) {
        const QString root = f.toObject().value("path").toString();
        if (!QFileInfo(root).isDir())
            continue;
        dirs << root;
        QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext() && dirs.size() < 4000)
            dirs << it.next();
    }
    if (!dirs.isEmpty())
        m_watcher.addPaths(dirs);
}

// ---------------------------------------------------------------- lyrics

void Backend::searchLyrics(qint64 songId, const QString &artist, const QString &title) {
    const QVariantMap song = Library::get(songId);
    const int gen = ++m_searchGen; // a newer search replaces this one
    if (song.isEmpty()) {
        m_lyricsSearch = {{"songId", songId}, {"running", false}, {"error", "notfound"}, {"candidates", QVariantList()}};
        emit lyricsSearchChanged();
        return;
    }
    m_lyricsSearch = {{"songId", songId}, {"running", true}, {"error", ""}, {"candidates", QVariantList()}};
    emit lyricsSearchChanged();
    const QString a = artist.isEmpty() ? song.value("artist").toString() : artist;
    const QString t = title.isEmpty() ? song.value("title").toString() : title;
    const QString path = song.value("path").toString();
    m_pool.start([this, gen, songId, a, t, path] {
        const double length = Lrclib::length(path);
        QString error;
        const QList<QJsonObject> hits = Lrclib::candidates(a, t, length, &error);
        QMetaObject::invokeMethod(this, [this, gen, songId, length, hits, error] {
            if (gen != m_searchGen)
                return;
            m_hits.insert(songId, {length, hits}); // the full lyrics stay here
            QVariantList candidates;
            for (int i = 0; i < hits.size(); ++i) {
                const QJsonObject &h = hits[i];
                candidates.append(QVariantMap{{"index", i}, {"artist", h.value("artist").toVariant()},
                                              {"title", h.value("title").toVariant()}, {"album", h.value("album").toVariant()},
                                              {"duration", h.value("duration").toVariant()}, {"delta", h.value("delta").toVariant()},
                                              {"synced", h.value("synced").toBool()}, {"preview", h.value("preview").toVariant()}});
            }
            QString kind;
            if (!error.isEmpty())
                kind = error == "service unavailable" ? "network" : error.contains("timed out") ? "timeout" : error;
            if (!error.isEmpty())
                qWarning("lyrics search failed: %s", qPrintable(error));
            m_lyricsSearch = {{"songId", songId}, {"running", false}, {"error", candidates.isEmpty() ? kind : QString()}, {"candidates", candidates}};
            emit lyricsSearchChanged();
        }, Qt::QueuedConnection);
    });
}

QVariantMap Backend::saveLyrics(qint64 songId, int index) {
    const QVariantMap song = Library::get(songId);
    if (song.isEmpty())
        return {{"ok", false}, {"error", "notfound"}};
    if (!m_hits.contains(songId))
        return {{"ok", false}, {"error", "search first"}};
    const auto &[length, hits] = m_hits.value(songId);
    if (index < 0 || index >= hits.size())
        return {{"ok", false}, {"error", "no such candidate"}};
    const QString status = writeLyrics(song, Lrclib::toLrc(hits[index], length));
    if (status.isEmpty())
        return {{"ok", false}, {"error", "write"}};
    return {{"ok", true}, {"status", status}};
}

// Writes a song's .lrc (the first earlier version is kept as .lrc.bak), then
// refreshes its row and the song on stage. The new status, or "" on failure.
QString Backend::writeLyrics(const QVariantMap &song, const QString &text) {
    const QString path = song.value("path").toString();
    QString target = Library::lrcFor(path);
    if (target.isEmpty())
        target = Library::lrcTarget(path);
    const QString bak = target + ".bak";
    QString error;
    if (QFileInfo::exists(target) && !QFileInfo::exists(bak)) {
        bool ok = false;
        const QString old = Library::readText(target, &ok);
        if (!ok || !Library::writeLrc(bak, old, &error))
            qWarning("could not back up %s: %s", qPrintable(target), qPrintable(error));
    }
    if (!Library::writeLrc(target, text, &error)) {
        qCritical("could not write %s: %s", qPrintable(target), qPrintable(error));
        return {};
    }
    const QString status = Library::refresh(path);
    m_engine.reloadLyrics(song.value("id").toLongLong());
    m_book.refreshPath(path, status);
    m_songs.refreshPath(path, status);
    m_facets = Library::facets();
    emit libraryChanged();
    return status;
}

void Backend::checkWhisper() {
    const QJsonObject cfg = m_cfg;
    m_pool.start([this, cfg] {
        const bool ready = Whisper::available(cfg);
        QMetaObject::invokeMethod(this, [this, ready] {
            if (ready != m_whisperReady) {
                m_whisperReady = ready;
                emit timingChanged();
            }
        }, Qt::QueuedConnection);
    });
}

QString Backend::timeLyrics(qint64 songId, const QString &lang) {
    const QVariantMap song = Library::get(songId);
    if (song.isEmpty())
        return "notfound";
    const QString kind = song.value("kind").toString();
    if (kind != "audio" && kind != "video")
        return "kind";
    if (m_timing.value("running").toBool())
        return "busy";
    if (!m_whisperReady)
        return "unavailable";
    // A fresh record at once: the dialog must not show the last song's result.
    m_timing = {{"running", true}, {"id", songId}, {"error", ""}, {"result", ""}, {"share", 0.0}, {"status", ""}};
    emit timingChanged();
    const QJsonObject cfg = m_cfg;
    // Closing the window must not throw the timing away: the app stays
    // running, windowless, until the lyrics are written.
    auto keep = std::make_shared<QEventLoopLocker>();
    m_pool.start([this, cfg, song, lang, keep]() mutable {
        Whisper::Timed timed;
        QString error;
        try {
            timed = Whisper::timeSong(cfg, song, lang.isEmpty() ? "auto" : lang);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
            if (error.isEmpty())
                error = "failed";
        }
        QMetaObject::invokeMethod(this, [this, song, timed, error, keep = std::move(keep)] {
            const QString path = song.value("path").toString();
            if (error.isEmpty()) {
                const QString status = writeLyrics(song, timed.lrc);
                m_timing.insert("result", timed.what);
                m_timing.insert("share", std::round(timed.share * 100) / 100);
                m_timing.insert("status", status);
                if (status.isEmpty())
                    m_timing.insert("error", "could not write the lyrics");
                qInfo("speech recognition %s %s (%.0f%% of words heard)", qPrintable(timed.what), qPrintable(path), timed.share * 100);
            } else {
                qCritical("speech recognition failed for %s: %s", qPrintable(path), qPrintable(error));
                m_timing.insert("error", error);
            }
            m_timing.insert("running", false);
            emit timingChanged();
        }, Qt::QueuedConnection);
    });
    return {};
}

// ---------------------------------------------------------------- import

QString Backend::inboxPath() const {
    const QString inbox = m_cfg.value("inbox").toString();
    return Paths::expandUser(inbox.isEmpty() ? "~/Downloads" : inbox);
}

void Backend::checkInbox() {
    const QString inbox = inboxPath();
    const QString dest = Importer::defaultDest(m_cfg);
    m_pool.start([this, inbox, dest] {
        QStringList skipped;
        QList<Importer::Group> groups;
        try {
            groups = Importer::plan(inbox, &skipped);
        } catch (const std::exception &e) {
            qWarning("inbox %s: %s", qPrintable(inbox), e.what());
        }
        QVariantList list;
        for (const Importer::Group &g : groups) {
            QStringList files;
            for (const QString &f : g.files)
                files << QFileInfo(f).fileName();
            list.append(QVariantMap{{"name", g.name}, {"kind", g.kind}, {"hasLrc", g.hasLrc}, {"files", files}});
        }
        QStringList skippedNames;
        for (const QString &s : skipped)
            skippedNames << QFileInfo(s).fileName();
        QMetaObject::invokeMethod(this, [this, inbox, dest, list, skippedNames] {
            m_inbox = {{"inbox", inbox}, {"dest", dest}, {"groups", list}, {"skipped", skippedNames}};
            emit importChanged();
        }, Qt::QueuedConnection);
    });
}

QString Backend::importInbox(const QStringList &names) {
    if (m_importing)
        return "busy";
    QList<Importer::Group> picked;
    try {
        QStringList skipped;
        for (const Importer::Group &g : Importer::plan(inboxPath(), &skipped))
            if (names.contains(g.name))
                picked << g;
    } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
    }
    if (picked.isEmpty())
        return "nothing";
    m_importing = true;
    m_importLog.clear();
    emit importChanged();
    const QString dest = Importer::defaultDest(m_cfg);
    const QJsonObject cfg = m_cfg;
    auto say = [this](const QString &line) {
        QMetaObject::invokeMethod(this, [this, line] {
            m_importLog.append(line);
            while (m_importLog.size() > 30)
                m_importLog.removeFirst();
            emit importChanged();
        }, Qt::QueuedConnection);
    };
    // An import half done when the window closes finishes, and is scanned in.
    auto keep = std::make_shared<QEventLoopLocker>();
    m_pool.start([this, picked, dest, cfg, say, keep]() mutable {
        QJsonObject copy = cfg;
        try {
            const QStringList got = Importer::importGroups(picked, dest, false, true, &copy, say);
            say(got.isEmpty() ? QString("nothing imported") : QString("imported %1: %2").arg(got.size()).arg(got.join(", ")));
        } catch (const std::exception &e) {
            qCritical("inbox import failed: %s", e.what());
            say(QString("error: %1").arg(QString::fromUtf8(e.what())));
        }
        QMetaObject::invokeMethod(this, [this, keep = std::move(keep)] {
            m_importing = false;
            emit importChanged();
            startScan(false);
            checkInbox(); // imported files left the inbox
        }, Qt::QueuedConnection);
    });
    return {};
}

// ---------------------------------------------------------------- checks

void Backend::runDoctor() {
    if (m_doctorRunning)
        return;
    m_doctorRunning = true;
    emit doctorChanged();
    const QJsonObject cfg = m_cfg;
    const QVariantMap state{{"phase", m_engine.phase()}, {"song", m_engine.song()}, {"error", m_engine.error()}, {"ready", m_engine.isReady()}};
    m_pool.start([this, cfg, state] {
        const QString report = Doctor::report(cfg, state);
        QMetaObject::invokeMethod(this, [this, report] {
            m_doctorReport = report;
            m_doctorRunning = false;
            emit doctorChanged();
        }, Qt::QueuedConnection);
    });
}
