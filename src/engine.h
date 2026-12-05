#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <optional>

#include "player.h"

// The karaoke machine: the queue, the song on stage and its live key, tempo,
// sync and vocal layers. Runs on the GUI thread and never blocks it: mpv is
// asynchronous and preparing a song happens on a worker.
//
// phase: idle -> prep (rendering) -> intro (title card) -> playing <-> paused,
// with error (shown 5 s, then the next song) from any of them.
class Engine : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QVariantMap song READ song NOTIFY changed)
    Q_PROPERTY(int rev READ rev NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int key READ key NOTIFY changed)
    Q_PROPERTY(double tempo READ tempo NOTIFY changed)
    Q_PROPERTY(double lyricOffset READ lyricOffset NOTIFY changed)
    Q_PROPERTY(bool melody READ melody NOTIFY changed)
    Q_PROPERTY(bool chorus READ chorus NOTIFY changed)
    Q_PROPERTY(bool canMelody READ canMelody NOTIFY changed)
    Q_PROPERTY(bool canChorus READ canChorus NOTIFY changed)
    Q_PROPERTY(int volume READ volume NOTIFY changed)
    Q_PROPERTY(double duration READ duration NOTIFY changed)
    Q_PROPERTY(QString video READ video NOTIFY changed)
    Q_PROPERTY(QString cdg READ cdg NOTIFY changed)
    // When the intro ends (ms since the epoch) and how long it is in all.
    Q_PROPERTY(double introEndsAt READ introEndsAt NOTIFY changed)
    Q_PROPERTY(int introLength READ introLength NOTIFY changed)
    // When the error screen moves on to the next song (ms since the epoch).
    Q_PROPERTY(double errorEndsAt READ errorEndsAt NOTIFY changed)
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
    Q_PROPERTY(QVariantList lyrics READ lyrics NOTIFY lyricsChanged)
    Q_PROPERTY(bool ready READ isReady NOTIFY changed)

public:
    static constexpr int KeyMin = -12, KeyMax = 12;
    static constexpr double TempoMin = 0.5, TempoMax = 1.5;
    static constexpr int LoadTimeoutMs = 5000; // mpv's time to open a prepared file
    static constexpr int ErrorMs = 5000;

    // cfg is the app's live config, shared with the Backend; saveConfig writes it.
    Engine(QJsonObject *cfg, std::function<void()> saveConfig, QObject *parent = nullptr);
    ~Engine() override;

    // Starts mpv, or connects to `socket` (the tests' fake mpv).
    void start(const QString &socket = {});
    // How prepare() is done: Player::prepare, replaced in tests.
    void setLoadTimeout(int ms) { m_loadTimeoutMs = ms; }
    void setPreparer(std::function<Prepared(const QVariantMap &, const QJsonObject &)> preparer) { m_prepare = std::move(preparer); }

    QString phase() const { return m_phase; }
    QVariantMap song() const { return m_song; }
    int rev() const { return m_rev; }
    QString error() const { return m_error; }
    int key() const { return m_key; }
    double tempo() const { return m_tempo; }
    double lyricOffset() const { return m_offset; }
    bool melody() const { return m_melody; }
    bool chorus() const { return m_chorus; }
    bool canMelody() const { return m_prep && m_prep->layers.value("melody"); }
    bool canChorus() const { return m_prep && m_prep->layers.value("chorus"); }
    int volume() const;
    double duration() const { return m_duration; }
    QString video() const { return m_prep ? m_prep->video : QString(); }
    QString cdg() const { return m_prep ? m_prep->cdg : QString(); }
    double introEndsAt() const { return m_introEndsAt; }
    int introLength() const { return m_introLength; }
    double errorEndsAt() const { return m_errorEndsAt; }
    QVariantList queue() const;
    QVariantList lyrics() const { return m_lyricsVariant; }
    bool isReady() const { return m_mpv.isReady(); }
    const Lyrics::Lines &lines() const;

    // Song time now (mpv's time-pos, carried forward between its updates), or -1.
    Q_INVOKABLE double clock() const;
    // The lyrics stage at song time t: {now, page, dots}.
    Q_INVOKABLE QVariantMap stage(double t) const;

    // Queue a song: at the end, first (top), or at index `at` (undo of a removal).
    Q_INVOKABLE int reserve(const QVariantMap &song, bool top = false, int at = -1);
    Q_INVOKABLE void unqueue(int qid);
    Q_INVOKABLE void moveTop(int qid);
    Q_INVOKABLE void clearQueue();
    // Puts items back as they were (undo of clear).
    Q_INVOKABLE void restoreQueue(const QVariantList &items);
    Q_INVOKABLE void next();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void changeKey(int delta);
    Q_INVOKABLE void resetKey();
    Q_INVOKABLE void changeTempo(double delta);
    // Lyrics later (+) or earlier (-), saved to the song's .lrc (or the config).
    Q_INVOKABLE bool changeSync(double delta);
    Q_INVOKABLE bool setSync(double seconds);
    // Puts lyric line `line` where the singer is now; false when not singing.
    Q_INVOKABLE bool syncLine(int line);
    Q_INVOKABLE void toggleLayer(const QString &layer);
    Q_INVOKABLE void setVolume(int volume);
    // The song's .lrc changed (lyrics saved or timed): read it again.
    bool reloadLyrics(qint64 songId);
    void quit();

signals:
    void changed();
    void queueChanged();
    void lyricsChanged();
    // A song failed to play (for the log and the doctor).
    void songFailed(const QString &path, const QString &message);
    // The engine rewrote this song's .lrc (a sync change): its song book row changed.
    void lyricsWritten(const QString &path);

private:
    void advance();
    void prepared(int gen, std::optional<Prepared> prep, const QString &error);
    void startPlayback(int gen);
    void loaded(int gen);
    void fail(int gen, const QString &message);
    void applyGraph();
    double lrcOffset(const QString &path) const;
    void setLines(const Lyrics::Lines &lines);
    void bump() { emit changed(); }

    QJsonObject *m_cfg;
    std::function<void()> m_saveConfig;
    std::function<Prepared(const QVariantMap &, const QJsonObject &)> m_prepare;
    Mpv m_mpv;
    QThreadPool m_pool;

    struct Item {
        int qid;
        QVariantMap song;
    };
    QList<Item> m_queue;
    int m_nextQid = 1;

    QString m_phase = "idle";
    QVariantMap m_song;
    std::optional<Prepared> m_prep;
    Lyrics::Lines m_noLines;
    QVariantList m_lyricsVariant;
    int m_gen = 0;
    int m_rev = 0;
    int m_key = 0;
    double m_tempo = 1.0;
    double m_offset = 0.0;
    bool m_melody = false;
    bool m_chorus = true;
    QString m_error;
    double m_introEndsAt = 0;
    int m_introLength = 0;
    double m_errorEndsAt = 0;
    int m_loadingGen = -1;
    int m_loadTimeoutMs = LoadTimeoutMs;

    // The clock: mpv's last time-pos, when it came, and whether it runs.
    double m_pos = -1;
    QElapsedTimer m_posAge;
    bool m_paused = true;
    double m_duration = 0;

    QTimer m_introTimer;
    QTimer m_loadTimer;
    QTimer m_errorTimer;
};
