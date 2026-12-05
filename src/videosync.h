#pragma once

#include <QMediaPlayer>
#include <QObject>
#include <QPointer>
#include <QVideoSink>

#include "engine.h"

// The song's video, muted, following the engine's clock: mpv plays the sound,
// this keeps the picture with it. It plays at the engine's tempo and seeks
// when it is more than SeekAfter behind or ahead (a restart, a pause, a
// stall), checked whenever the player moves on and whenever the engine changes.
class VideoSync : public QObject {
    Q_OBJECT
    Q_PROPERTY(Engine *engine READ engine WRITE setEngine NOTIFY changed)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY changed)
    Q_PROPERTY(QVideoSink *videoSink READ videoSink WRITE setVideoSink NOTIFY changed)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)

public:
    static constexpr double SeekAfter = 0.3;

    explicit VideoSync(QObject *parent = nullptr);

    Engine *engine() const { return m_engine; }
    void setEngine(Engine *engine);
    QString source() const { return m_source; }
    void setSource(const QString &path);
    QVideoSink *videoSink() const { return m_sink; }
    void setVideoSink(QVideoSink *sink);
    bool hasFrame() const { return m_hasFrame; }
    // Where the picture is, in seconds (for tests).
    double position() const { return m_player.position() / 1000.0; }

signals:
    void changed();
    void hasFrameChanged();

private:
    void follow();

    QMediaPlayer m_player;
    QPointer<Engine> m_engine;
    QPointer<QVideoSink> m_sink;
    QString m_source;
    bool m_hasFrame = false;
};
