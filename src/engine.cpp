#include "engine.h"

#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QPointer>
#include <cmath>

#include "library.h"

namespace {
double nowMs() { return double(QDateTime::currentMSecsSinceEpoch()); }
double round2(double v) { return std::nearbyint(v * 100.0) / 100.0; }
bool live(const QString &phase) { return phase == "playing" || phase == "paused"; }
}

Engine::Engine(QJsonObject *cfg, std::function<void()> saveConfig, QObject *parent)
    : QObject(parent), m_cfg(cfg), m_saveConfig(std::move(saveConfig)), m_prepare(Player::prepare) {
    m_pool.setMaxThreadCount(2);
    m_melody = m_cfg->value("melody").toBool();
    m_chorus = m_cfg->value("chorus").toBool(true);
    for (QTimer *t : {&m_introTimer, &m_loadTimer, &m_errorTimer})
        t->setSingleShot(true);
    connect(&m_introTimer, &QTimer::timeout, this, [this] { startPlayback(m_gen); });
    connect(&m_loadTimer, &QTimer::timeout, this, [this] {
        if (m_loadingGen == m_gen)
            fail(m_gen, "mpv could not open " + (m_prep ? m_prep->audio : QString()));
    });
    connect(&m_errorTimer, &QTimer::timeout, this, &Engine::advance);

    connect(&m_mpv, &Mpv::ready, this, [this] {
        m_mpv.set("volume", volume());
        for (const char *p : {"time-pos", "duration", "pause"})
            m_mpv.observe(p);
        qInfo("engine ready");
        bump();
    });
    connect(&m_mpv, &Mpv::failed, this, [this](const QString &reason) {
        qCritical("%s", qPrintable(reason));
        if (m_phase != "idle")
            fail(m_gen, reason);
        bump();
    });
    connect(&m_mpv, &Mpv::propertyChanged, this, [this](const QString &name, const QJsonValue &value) {
        if (name == "time-pos") {
            m_pos = value.isDouble() ? value.toDouble() : -1;
            m_posAge.restart();
        } else if (name == "duration") {
            const double d = value.isDouble() ? value.toDouble() : 0;
            if (d != m_duration) {
                m_duration = d;
                bump();
            }
        } else if (name == "pause") {
            if (m_pos >= 0 && !m_paused)
                m_pos = clock();
            m_posAge.restart();
            m_paused = value.toBool(true);
        }
    });
    connect(&m_mpv, &Mpv::fileLoaded, this, [this] {
        if (m_loadingGen == m_gen)
            loaded(m_gen);
    });
    connect(&m_mpv, &Mpv::endFile, this, [this](const QString &reason) {
        if (m_loadingGen == m_gen && reason == "error")
            fail(m_gen, "mpv could not open " + (m_prep ? m_prep->audio : QString()));
        else if (live(m_phase) && reason == "eof")
            advance();
        else if (live(m_phase) && reason == "error")
            fail(m_gen, "mpv could not play this file");
    });
}

Engine::~Engine() {
    quit();
    m_pool.clear();
    m_pool.waitForDone();
}

void Engine::start(const QString &socket) {
    if (socket.isEmpty())
        m_mpv.start();
    else
        m_mpv.connectTo(socket);
}

void Engine::quit() {
    ++m_gen;
    for (QTimer *t : {&m_introTimer, &m_loadTimer, &m_errorTimer})
        t->stop();
    m_mpv.close();
}

int Engine::volume() const { return m_cfg->value("volume").toInt(80); }

QVariantList Engine::queue() const {
    QVariantList out;
    for (const Item &item : m_queue)
        out.append(QVariantMap{{"qid", item.qid}, {"song", item.song}});
    return out;
}

const Lyrics::Lines &Engine::lines() const { return m_prep ? m_prep->lyrics : m_noLines; }

void Engine::setLines(const Lyrics::Lines &lines) {
    m_lyricsVariant.clear();
    for (const Lyrics::Line &line : lines)
        m_lyricsVariant.append(QVariant(Lyrics::toVariant(line)));
    emit lyricsChanged();
}

double Engine::clock() const {
    if (m_pos < 0)
        return -1;
    if (m_paused || m_phase != "playing" || !m_posAge.isValid())
        return m_pos;
    // mpv reports time-pos many times a second; between reports the song runs
    // on at the tempo, but never further than a second past the last one.
    return m_pos + std::min(1.0, m_posAge.elapsed() / 1000.0) * m_tempo;
}

QVariantMap Engine::stage(double t) const {
    const Lyrics::Page p = Lyrics::pickPage(lines(), t);
    return {{"now", p.now}, {"page", p.page}, {"dots", Lyrics::countInDots(lines(), t)}};
}

// ---------------------------------------------------------------- queue

int Engine::reserve(const QVariantMap &song, bool top, int at) {
    const Item item{m_nextQid++, song};
    const int n = int(m_queue.size());
    m_queue.insert(top ? 0 : at < 0 ? n : std::clamp(at, 0, n), item);
    emit queueChanged();
    if (m_phase == "idle")
        advance();
    return item.qid;
}

void Engine::unqueue(int qid) {
    m_queue.removeIf([qid](const Item &i) { return i.qid == qid; });
    emit queueChanged();
}

void Engine::moveTop(int qid) {
    for (int i = 0; i < m_queue.size(); ++i)
        if (m_queue[i].qid == qid) {
            m_queue.move(i, 0);
            emit queueChanged();
            return;
        }
}

void Engine::clearQueue() {
    m_queue.clear();
    emit queueChanged();
}

void Engine::restoreQueue(const QVariantList &items) {
    QList<Item> back;
    for (const QVariant &v : items) {
        const QVariantMap m = v.toMap();
        back.append({m.value("qid").toInt(), m.value("song").toMap()});
    }
    m_queue = back + m_queue;
    emit queueChanged();
    if (m_phase == "idle" && !m_queue.isEmpty())
        advance();
}

// ---------------------------------------------------------------- the song on stage

void Engine::next() { advance(); }

void Engine::advance() {
    ++m_gen;
    for (QTimer *t : {&m_introTimer, &m_loadTimer, &m_errorTimer})
        t->stop();
    m_loadingGen = -1;
    m_mpv.command({"stop"}, [](const QJsonValue &, const QString &) {});
    m_pos = -1;
    m_paused = true;
    m_duration = 0;
    m_prep.reset();
    m_error.clear();
    m_errorEndsAt = 0;
    ++m_rev;
    if (m_queue.isEmpty()) {
        m_phase = "idle";
        m_song.clear();
        setLines({});
        bump();
        return;
    }
    m_song = m_queue.takeFirst().song;
    m_key = 0;
    m_tempo = 1.0;
    m_offset = lrcOffset(m_song.value("path").toString());
    m_melody = m_cfg->value("melody").toBool();
    m_chorus = m_cfg->value("chorus").toBool(true);
    m_phase = "prep";
    m_introLength = m_cfg->value("intro").toInt(5);
    m_introEndsAt = nowMs() + m_cfg->value("intro").toDouble(5) * 1000.0;
    setLines({});
    emit queueChanged();
    bump();

    const int gen = m_gen;
    const QVariantMap song = m_song;
    const QJsonObject cfg = *m_cfg;
    const auto prepare = m_prepare;
    m_pool.start([this, gen, song, cfg, prepare] {
        std::optional<Prepared> prep;
        QString error;
        try {
            prep = prepare(song, cfg);
        } catch (const std::exception &e) { // no SoundFont, bad file, ffmpeg failure: shown, then the next song
            error = QString::fromUtf8(e.what());
        }
        // The destructor waits for this pool, so `this` is still alive here.
        QMetaObject::invokeMethod(this, [this, gen, prep, error] { prepared(gen, prep, error); }, Qt::QueuedConnection);
    });
}

void Engine::prepared(int gen, std::optional<Prepared> prep, const QString &error) {
    if (gen != m_gen)
        return;
    if (!prep) {
        qCritical("could not prepare %s: %s", qPrintable(m_song.value("path").toString()), qPrintable(error));
        fail(gen, error);
        return;
    }
    m_prep = std::move(prep);
    setLines(m_prep->lyrics);
    m_phase = "intro";
    bump();
    m_introTimer.start(int(std::max(0.0, m_introEndsAt - nowMs())));
}

void Engine::startPlayback(int gen) {
    if (gen != m_gen || m_phase != "intro" || !m_prep || m_loadingGen == gen)
        return;
    m_introTimer.stop();
    m_introEndsAt = nowMs();
    bump();
    m_mpv.set("pause", true);
    applyGraph();
    m_mpv.command({"loadfile", m_prep->audio, "replace"}, [this, gen](const QJsonValue &, const QString &error) {
        if (gen != m_gen)
            return;
        if (!error.isEmpty()) {
            fail(gen, "mpv: " + error);
            return;
        }
        m_loadingGen = gen;
        m_loadTimer.start(m_loadTimeoutMs);
        // In case file-loaded came before this reply.
        m_mpv.command({"get_property", "duration"}, [this, gen](const QJsonValue &d, const QString &e) {
            if (e.isEmpty() && d.isDouble() && gen == m_gen && m_loadingGen == gen)
                loaded(gen);
        });
    });
}

void Engine::loaded(int gen) {
    if (gen != m_gen || m_loadingGen != gen)
        return;
    m_loadingGen = -1;
    m_loadTimer.stop();
    m_mpv.set("speed", m_tempo); // the tempo may have changed during the intro
    m_mpv.set("pause", false, [this, gen](const QJsonValue &, const QString &error) {
        if (!error.isEmpty())
            fail(gen, "mpv: " + error);
    });
    m_phase = "playing";
    m_paused = false;
    m_pos = 0;
    m_posAge.restart();
    bump();
}

void Engine::fail(int gen, const QString &message) {
    if (gen != m_gen || m_phase == "error")
        return;
    const QString path = m_song.value("path").toString();
    qCritical("song failed: %s (%s)", qPrintable(message), qPrintable(path));
    m_loadingGen = -1;
    m_loadTimer.stop();
    m_introTimer.stop();
    m_phase = "error";
    m_error = message;
    m_errorEndsAt = nowMs() + ErrorMs;
    m_errorTimer.start(ErrorMs);
    emit songFailed(path, message);
    bump();
}

// ---------------------------------------------------------------- live controls

void Engine::applyGraph() {
    if (m_prep)
        m_mpv.set("lavfi-complex", Player::graph(m_prep->layers, m_melody, m_chorus, m_key));
}

void Engine::pause() {
    if (m_phase == "prep") { // skip the intro once the song is ready
        m_introEndsAt = nowMs();
        bump();
    } else if (m_phase == "intro") {
        startPlayback(m_gen);
    } else if (live(m_phase)) {
        const bool playing = m_phase == "playing";
        if (playing && m_pos >= 0)
            m_pos = clock();
        m_posAge.restart();
        m_paused = playing;
        m_mpv.set("pause", playing);
        m_phase = playing ? "paused" : "playing";
        bump();
    }
}

void Engine::restart() {
    if (!live(m_phase))
        return;
    m_mpv.command({"seek", 0, "absolute"});
    m_pos = 0;
    m_posAge.restart();
}

void Engine::changeKey(int delta) {
    m_key = std::clamp(m_key + delta, KeyMin, KeyMax);
    applyGraph();
    bump();
}

void Engine::resetKey() {
    m_key = 0;
    applyGraph();
    bump();
}

void Engine::changeTempo(double delta) {
    if (m_pos >= 0)
        m_pos = clock();
    m_posAge.restart();
    m_tempo = round2(std::clamp(m_tempo + delta, TempoMin, TempoMax));
    if (live(m_phase))
        m_mpv.set("speed", m_tempo);
    bump();
}

double Engine::lrcOffset(const QString &path) const {
    const QString lrc = Library::lrcFor(path);
    if (!lrc.isEmpty()) {
        bool ok = false;
        const QString text = Library::readText(lrc, &ok);
        if (ok)
            return Lyrics::lrcGetOffset(text);
    }
    return m_cfg->value("offsets").toObject().value(path).toDouble(0.0);
}

bool Engine::changeSync(double delta) { return setSync(m_offset + delta); }

bool Engine::setSync(double seconds) {
    if (m_song.isEmpty())
        return false;
    const QString path = m_song.value("path").toString();
    m_offset = round2(std::clamp(seconds, -60.0, 60.0));
    bump();
    const QString lrc = Library::lrcFor(path);
    if (!lrc.isEmpty()) { // written into the .lrc, so it outlives renames
        bool ok = false;
        const QString text = Library::readText(lrc, &ok);
        QString error;
        if (ok && Library::writeLrc(lrc, Lyrics::lrcSetOffset(text, m_offset), &error)) {
            emit lyricsWritten(path);
            return true;
        }
        qWarning("could not write %s (%s), keeping the offset in the config", qPrintable(lrc), qPrintable(error));
    }
    QJsonObject offsets = m_cfg->value("offsets").toObject();
    if (m_offset != 0.0)
        offsets.insert(path, m_offset);
    else
        offsets.remove(path);
    m_cfg->insert("offsets", offsets);
    m_saveConfig();
    return true;
}

bool Engine::syncLine(int line) {
    if (!live(m_phase) || !m_prep)
        return false;
    const Lyrics::Lines &all = lines();
    if (line < 0 || line >= all.size() || all[line].isEmpty())
        return false;
    const double pos = clock();
    if (pos < 0)
        return false;
    return setSync(pos - all[line].first().start);
}

void Engine::toggleLayer(const QString &layer) {
    if (!(m_prep && m_prep->layers.value(layer)) || (layer != "melody" && layer != "chorus"))
        return; // this song has no such layer
    bool &on = layer == "melody" ? m_melody : m_chorus;
    on = !on;
    m_cfg->insert(layer, on);
    m_saveConfig();
    applyGraph();
    bump();
}

void Engine::setVolume(int volume) {
    const int v = std::clamp(volume, 0, 130);
    m_cfg->insert("volume", v);
    m_saveConfig();
    m_mpv.set("volume", v);
    bump();
}

bool Engine::reloadLyrics(qint64 songId) {
    const QString kind = m_song.value("kind").toString();
    if (!m_prep || m_song.value("id").toLongLong() != songId || (kind != "audio" && kind != "video"))
        return false;
    const QString path = m_song.value("path").toString();
    const QString lrc = Library::lrcFor(path);
    m_prep->lyrics = lrc.isEmpty() ? Lyrics::Lines() : Lyrics::parseLrc(Library::readText(lrc));
    m_offset = lrcOffset(path);
    m_song.insert("lyrics", Library::lyricsStatus(path, kind));
    ++m_rev;
    setLines(m_prep->lyrics);
    bump();
    return true;
}
