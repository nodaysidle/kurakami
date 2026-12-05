#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>

#include "engine.h"
#include "songlist.h"

// What the window works with besides the engine: the config, the song book
// (scanning, watching its folders, the two song lists), and the settings.
// Slow work (scans) runs on a worker; the config is only touched here, on
// the GUI thread, and workers get a copy.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString lang READ lang NOTIFY configChanged)
    // The config as the settings show it (no token).
    Q_PROPERTY(QVariantMap config READ config NOTIFY configChanged)
    Q_PROPERTY(QVariantMap facets READ facets NOTIFY libraryChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
    Q_PROPERTY(int scanCount READ scanCount NOTIFY scanChanged)
    Q_PROPERTY(QString scanError READ scanError NOTIFY scanChanged)
    Q_PROPERTY(SongList *book READ book CONSTANT)
    Q_PROPERTY(SongList *songs READ songs CONSTANT)
    // The last lyrics search: {songId, running, error, candidates}.
    Q_PROPERTY(QVariantMap lyricsSearch READ lyricsSearch NOTIFY lyricsSearchChanged)
    // Speech recognition: installed?, and the song being timed:
    // {running, id, error, result (timed|transcribed), share, status}.
    Q_PROPERTY(bool whisperReady READ whisperReady NOTIFY timingChanged)
    Q_PROPERTY(QVariantMap timing READ timing NOTIFY timingChanged)
    // The inbox: {inbox, dest, groups: [{name, kind, hasLrc, files}], skipped}.
    Q_PROPERTY(QVariantMap inbox READ inbox NOTIFY importChanged)
    Q_PROPERTY(bool importing READ importing NOTIFY importChanged)
    Q_PROPERTY(QStringList importLog READ importLog NOTIFY importChanged)
    Q_PROPERTY(QString doctorReport READ doctorReport NOTIFY doctorChanged)
    Q_PROPERTY(bool doctorRunning READ doctorRunning NOTIFY doctorChanged)

public:
    // languageFile: where the app's own en/tl choice is written for the
    // Translator; empty leaves the language to someone else (the look tool).
    explicit Backend(const QString &languageFile = {}, QObject *parent = nullptr);
    ~Backend() override;

    Engine *engine() { return &m_engine; }
    QJsonObject &cfg() { return m_cfg; }
    void saveConfig();

    QString lang() const { return m_cfg.value("lang").toString("en"); }
    QVariantMap config() const;
    QVariantMap facets() const { return m_facets; }
    bool scanning() const { return m_scanning; }
    int scanCount() const { return m_scanCount; }
    QString scanError() const { return m_scanError; }
    SongList *book() { return &m_book; }
    SongList *songs() { return &m_songs; }
    QVariantMap lyricsSearch() const { return m_lyricsSearch; }
    bool whisperReady() const { return m_whisperReady; }
    QVariantMap timing() const { return m_timing; }
    QVariantMap inbox() const { return m_inbox; }
    bool importing() const { return m_importing; }
    QStringList importLog() const { return m_importLog; }
    QString doctorReport() const { return m_doctorReport; }
    bool doctorRunning() const { return m_doctorRunning; }

    // The song with this number, or an empty map.
    Q_INVOKABLE QVariantMap songByNumber(qint64 number) const;
    // Queue a song; false when there is no such song.
    Q_INVOKABLE bool reserveNumber(qint64 number, bool top = false);
    Q_INVOKABLE bool reserveId(qint64 id, bool top = false);

    // A setting from the settings sheet; returns the error, or "" when saved.
    Q_INVOKABLE QString setConfig(const QString &key, const QVariant &value);
    // Language codes the song book filters to (empty: every language).
    Q_INVOKABLE void toggleLangFilter(const QString &code);
    // "" when added, else an error key: notdir.
    Q_INVOKABLE QString addFolder(const QString &path, int start, const QString &lang, const QString &country);
    Q_INVOKABLE void removeFolder(const QString &path);
    // The start number a new folder gets: past every existing folder's songs.
    Q_INVOKABLE int nextStart() const;
    // A path for people: the home folder as ~.
    Q_INVOKABLE QString displayPath(const QString &path) const;
    Q_INVOKABLE void rescan();
    // Numbers every song again from each folder's start (asks the user first).
    Q_INVOKABLE void rebuild();

    // Lyrics from lrclib.net for one song, in the background (lyricsSearch).
    Q_INVOKABLE void searchLyrics(qint64 songId, const QString &artist, const QString &title);
    // Writes candidate `index` of the last search as the song's .lrc:
    // {ok, status} or {ok: false, error}.
    Q_INVOKABLE QVariantMap saveLyrics(qint64 songId, int index);
    // Times (or writes down) one song's lyrics from its audio, in the
    // background (timing). "" when started, else notfound, kind, busy or unavailable.
    Q_INVOKABLE QString timeLyrics(qint64 songId, const QString &lang);
    // Looks again whether speech recognition is installed.
    Q_INVOKABLE void checkWhisper();
    // What the inbox holds, in the background (inbox).
    Q_INVOKABLE void checkInbox();
    // Moves the named inbox groups into the song book, in the background.
    // "" when started, else busy, nothing, or the error.
    Q_INVOKABLE QString importInbox(const QStringList &names);
    Q_INVOKABLE void runDoctor();

signals:
    void configChanged();
    void libraryChanged();
    void scanChanged();
    void lyricsSearchChanged();
    void timingChanged();
    void importChanged();
    void doctorChanged();

private:
    void startScan(bool rebuild);
    void scanFinished(int count, const QString &error, const QList<QPair<QString, QString>> &renamed);
    void watchFolders();
    void migrateOffsets();
    void writeLanguage();
    void refreshFacets();
    QString writeLyrics(const QVariantMap &song, const QString &text);
    QString inboxPath() const;

    QString m_languageFile;
    QJsonObject m_cfg;
    Engine m_engine;
    SongList m_book;
    SongList m_songs;
    QVariantMap m_facets;
    QThreadPool m_pool;
    bool m_scanning = false;
    bool m_scanAgain = false;
    bool m_rebuildAgain = false;
    int m_scanCount = 0;
    QString m_scanError;
    QFileSystemWatcher m_watcher;
    QVariantMap m_lyricsSearch;
    int m_searchGen = 0;
    QHash<qint64, QPair<double, QList<QJsonObject>>> m_hits; // song id -> (length, candidates)
    bool m_whisperReady = false;
    QVariantMap m_timing;
    QVariantMap m_inbox;
    bool m_importing = false;
    QStringList m_importLog;
    QString m_doctorReport;
    bool m_doctorRunning = false;
    QTimer m_watchDebounce;
};
