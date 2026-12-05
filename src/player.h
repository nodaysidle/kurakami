#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocalSocket>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>
#include <functional>

#include "lyrics.h"

// mpv over its JSON IPC socket. Everything is asynchronous: a command's reply
// comes back through its callback, mpv's events as signals. mpv plays the
// audio only; the window shows any video itself, muted, following mpv's clock.
class Mpv : public QObject {
    Q_OBJECT
public:
    // error is empty on success.
    using Reply = std::function<void(const QJsonValue &data, const QString &error)>;

    explicit Mpv(QObject *parent = nullptr);
    ~Mpv() override;

    // Starts mpv (plus $KURAOKE_MPV_OPTS) on a socket of its own, then connects:
    // ready() or failed(reason).
    void start();
    // Connects to something already listening at `path` (the tests' fake mpv).
    void connectTo(const QString &path);
    bool isReady() const { return m_ready; }

    void command(const QJsonArray &args, Reply reply = {});
    void set(const QString &name, const QJsonValue &value, Reply reply = {});
    // property-change events for `name` arrive as propertyChanged().
    void observe(const QString &name);
    void close();

    static constexpr int CommandTimeoutMs = 3000;

signals:
    void ready();
    void failed(const QString &reason);
    void propertyChanged(const QString &name, const QJsonValue &value);
    void fileLoaded();
    // reason: eof, stop, quit, error, redirect.
    void endFile(const QString &reason);

private:
    void tryConnect();
    void readLines();
    void send(const QJsonObject &message);

    QProcess *m_process = nullptr;
    QLocalSocket m_socket;
    QString m_path;
    QByteArray m_buffer;
    QHash<int, Reply> m_pending;
    int m_nextId = 0;
    int m_attempts = 0;
    bool m_ready = false;
    QTimer m_retry;
    QList<QJsonObject> m_queued; // commands sent before the socket connected
    QStringList m_observed;
};

// What playing a song takes, from Player::prepare.
struct Prepared {
    QString audio;              // the file mpv plays
    QMap<QString, int> layers;  // base, melody?, chorus? -> mpv audio track id
    Lyrics::Lines lyrics;
    QString video;              // shown muted beside the audio
    QString cdg;
};

namespace Player {
// mpv lavfi-complex: the stems mixed at live volumes, then shifted `key` semitones.
QString graph(const QMap<QString, int> &layers, bool melody, bool chorus, int key);
// The configured SoundFont, else the first one installed. Throws when none is.
QString findSoundfont(const QJsonObject &cfg);
// Every song kind turned into something mpv plays, with its lyrics. Slow work
// (MIDI rendering, stem mixing) is cached in Paths::cacheDir(). Blocks: run it
// off the GUI thread. Throws std::runtime_error with a message for the screen.
Prepared prepare(const QVariantMap &song, const QJsonObject &cfg);
// The sibling file with the same stem (any case) and one of `exts`.
QString sibling(const QString &path, const QStringList &exts);
}
