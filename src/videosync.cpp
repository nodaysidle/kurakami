#include "videosync.h"

#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>
#include <cmath>

VideoSync::VideoSync(QObject *parent) : QObject(parent) {
    m_player.setAudioOutput(nullptr); // mpv plays the sound
    connect(&m_player, &QMediaPlayer::positionChanged, this, &VideoSync::follow);
    connect(&m_player, &QMediaPlayer::mediaStatusChanged, this, &VideoSync::follow);
    connect(&m_player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &message) {
        qWarning("video %s: %s", qPrintable(m_source), qPrintable(message));
    });
}

void VideoSync::setEngine(Engine *engine) {
    if (engine == m_engine)
        return;
    if (m_engine)
        disconnect(m_engine, nullptr, this, nullptr);
    m_engine = engine;
    if (m_engine)
        connect(m_engine, &Engine::changed, this, &VideoSync::follow);
    emit changed();
    follow();
}

void VideoSync::setSource(const QString &path) {
    if (path == m_source)
        return;
    m_source = path;
    m_player.stop();
    m_player.setSource(path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path));
    if (m_hasFrame) {
        m_hasFrame = false;
        emit hasFrameChanged();
    }
    emit changed();
    follow();
}

void VideoSync::setVideoSink(QVideoSink *sink) {
    if (sink == m_sink)
        return;
    if (m_sink)
        disconnect(m_sink, nullptr, this, nullptr);
    m_sink = sink;
    m_player.setVideoSink(sink);
    if (m_sink)
        connect(m_sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
            if (frame.isValid() && !m_hasFrame) {
                m_hasFrame = true;
                emit hasFrameChanged();
            }
        });
    emit changed();
}

void VideoSync::follow() {
    if (!m_engine || m_source.isEmpty())
        return;
    const double t = m_engine->clock();
    const QString phase = m_engine->phase();
    if (t < 0 || (phase != "playing" && phase != "paused")) {
        if (m_player.playbackState() == QMediaPlayer::PlayingState)
            m_player.pause();
        return;
    }
    if (m_player.playbackRate() != m_engine->tempo())
        m_player.setPlaybackRate(m_engine->tempo());
    const bool playing = phase == "playing";
    if (playing && m_player.playbackState() != QMediaPlayer::PlayingState)
        m_player.play();
    else if (!playing && m_player.playbackState() == QMediaPlayer::PlayingState)
        m_player.pause();
    if (std::abs(position() - t) > SeekAfter && m_player.isSeekable())
        m_player.setPosition(qint64(t * 1000));
}
