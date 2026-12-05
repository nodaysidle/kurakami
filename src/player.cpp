#include "player.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <cmath>
#include <signal.h>
#include <stdexcept>
#include <sys/stat.h>

#include "library.h"
#include "paths.h"

namespace {

const QStringList AudioExt{".mp3", ".wav", ".flac", ".ogg", ".m4a", ".opus"};

QString runtimeDir() {
    const QString run = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return run.isEmpty() ? "/tmp" : run;
}

// Python's str() of a float, for cache keys the Python app also used.
QString pyFloat(double d) {
    QString s = QString::number(d, 'f', QLocale::FloatingPointShortest);
    if (!s.contains('.') && !s.contains("inf") && !s.contains("nan"))
        s += ".0";
    return s;
}

double mtime(const QString &path) {
    struct stat st;
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
        throw std::runtime_error(("cannot read " + path).toStdString());
    return double(st.st_mtim.tv_sec) + double(st.st_mtim.tv_nsec) * 1e-9;
}

[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

// Runs a tool to the end; throws with its last line of errors when it fails.
void run(const QStringList &args) {
    QProcess p;
    p.setStandardOutputFile(QProcess::nullDevice());
    p.start(args.first(), args.mid(1));
    if (!p.waitForStarted())
        fail(args.first() + " is not installed");
    p.waitForFinished(-1);
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        const QStringList lines = QString::fromUtf8(p.readAllStandardError()).trimmed().split('\n');
        const QString last = lines.last().trimmed();
        fail(QString("%1 failed: %2").arg(args.first(), last.isEmpty() ? QString::number(p.exitCode()) : last));
    }
}

int audioStreams(const QString &path) {
    QProcess p;
    p.start("ffprobe", {"-v", "error", "-select_streams", "a", "-show_entries", "stream=index", "-of", "csv=p=0", path});
    if (!p.waitForStarted())
        return 1;
    p.waitForFinished(-1);
    return int(QString::fromUtf8(p.readAllStandardOutput()).split(QRegularExpression("\\s+"), Qt::SkipEmptyParts).size());
}

using Groups = QList<QPair<QString, QStringList>>; // name -> files, base first

// One .mka with an audio stream per group; layers name -> mpv track id.
QMap<QString, int> mixStems(const QString &out, const Groups &groups) {
    QStringList args{"ffmpeg", "-v", "error", "-y"}, filters, names;
    int idx = 0;
    for (const auto &[name, files] : groups) {
        QString ins;
        for (int k = 0; k < files.size(); ++k) {
            args << "-i" << files[k];
            ins += QString("[%1:a]").arg(idx + k);
        }
        filters << (files.size() > 1 ? QString("%1amix=inputs=%2:normalize=0[%3]").arg(ins).arg(files.size()).arg(name)
                                     : QString("%1anull[%2]").arg(ins, name));
        idx += int(files.size());
        names << name;
    }
    args << "-filter_complex" << filters.join(';');
    for (const QString &n : names)
        args << "-map" << "[" + n + "]";
    run(args << "-c:a" << "flac" << out);
    QMap<QString, int> layers;
    for (int i = 0; i < names.size(); ++i)
        layers.insert(names[i], i + 1);
    return layers;
}

// The cache the Python app used too: <tag>-<sha1 of deps>.mka plus its layers in .json.
QPair<QString, QMap<QString, int>> cached(const QString &tag, const std::function<QMap<QString, int>(const QString &)> &make,
                                          const QStringList &deps) {
    const QString key = QString::fromLatin1(
        QCryptographicHash::hash(deps.join('|').toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
    QDir().mkpath(Paths::cacheDir());
    const QString base = Paths::cacheDir() + "/" + tag + "-" + key;
    const QString out = base + ".mka", meta = base + ".json";
    if (QFileInfo::exists(out) && QFileInfo::exists(meta)) {
        QFile f(meta);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            QMap<QString, int> layers;
            for (auto it = o.begin(); it != o.end(); ++it)
                layers.insert(it.key(), it.value().toInt());
            if (layers.contains("base"))
                return {out, layers};
        }
    }
    const QString tmp = base + ".part.mka";
    const QMap<QString, int> layers = make(tmp);
    QFile::remove(out);
    if (!QFile::rename(tmp, out))
        fail("cannot write " + out);
    QJsonObject o;
    for (auto it = layers.begin(); it != layers.end(); ++it)
        o.insert(it.key(), it.value());
    QSaveFile f(meta);
    f.setDirectWriteFallback(false);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
    return {out, layers};
}

Lyrics::Lines lrcLines(const QString &path) {
    const QString f = Library::lrcFor(path);
    return f.isEmpty() ? Lyrics::Lines() : Lyrics::parseLrc(Library::readText(f));
}

QByteArray readBytes(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        fail("cannot read " + path);
    return f.readAll();
}

void prepareChorus(const QString &folder, Prepared &out) {
    QMap<QString, QString> files; // lowercased stem -> file, sorted
    for (const QFileInfo &f : QDir(folder).entryInfoList(QDir::Files | QDir::Hidden, QDir::Name))
        if (AudioExt.contains(Library::suffix(f.fileName()).toLower()))
            files.insert(Library::stem(f.fileName()).toLower(), f.absoluteFilePath());
    if (files.isEmpty())
        fail("Chorus song has no audio file");
    static const QRegularExpression chorusRe("^(?:vocals_\\d+|harmony\\d*|backing\\d*)$");
    QStringList mel, cho, base;
    for (const char *n : {"vocals", "vocals_main"})
        if (files.contains(n))
            mel << files.value(n);
    for (auto it = files.begin(); it != files.end(); ++it)
        if (chorusRe.match(it.key()).hasMatch())
            cho << it.value();
    for (auto it = files.begin(); it != files.end(); ++it)
        if (!mel.contains(it.value()) && !cho.contains(it.value()) && it.key() != "preview" && it.key() != "crowd")
            base << it.value();
    if (base.isEmpty()) { // only vocal stems: play them as the backing
        base = mel;
        mel.clear();
    }
    if (QFileInfo::exists(folder + "/notes.mid"))
        out.lyrics = Lyrics::chorusMidLyrics(Lyrics::readSmf(readBytes(folder + "/notes.mid")));
    else if (QFileInfo::exists(folder + "/notes.chart"))
        out.lyrics = Lyrics::chartLyrics(Library::readText(folder + "/notes.chart"));
    if (base.size() == 1 && mel.isEmpty() && cho.isEmpty()) {
        out.audio = base.first();
        return;
    }
    Groups groups{{"base", base}};
    if (!mel.isEmpty()) groups.append({"melody", mel});
    if (!cho.isEmpty()) groups.append({"chorus", cho});
    QStringList deps{folder};
    for (const auto &g : groups)
        for (const QString &f : g.second)
            deps << pyFloat(mtime(f));
    for (const auto &g : groups)
        deps << g.first;
    const auto [audio, layers] = cached("chorus", [&](const QString &tmp) { return mixStems(tmp, groups); }, deps);
    out.audio = audio;
    out.layers = layers;
}

} // namespace

// ================================================================ Mpv

Mpv::Mpv(QObject *parent) : QObject(parent) {
    m_retry.setInterval(100);
    connect(&m_retry, &QTimer::timeout, this, &Mpv::tryConnect);
    connect(&m_socket, &QLocalSocket::readyRead, this, &Mpv::readLines);
    connect(&m_socket, &QLocalSocket::connected, this, [this] {
        m_retry.stop();
        m_ready = true;
        for (const QJsonObject &m : std::as_const(m_queued))
            send(m);
        m_queued.clear();
        emit ready();
    });
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
        if (!m_ready)
            return;
        m_ready = false;
        const auto pending = m_pending;
        m_pending.clear();
        for (const Reply &r : pending)
            if (r) r({}, "mpv stopped");
        emit failed("mpv stopped");
    });
}

Mpv::~Mpv() { close(); }

void Mpv::start() {
    const QString run = runtimeDir();
    m_path = QString("%1/kuraoke-kami-mpv-%2.sock").arg(run).arg(QCoreApplication::applicationPid());
    // Sockets left by an instance that was killed.
    for (const QString &old : QDir(run).entryList({"kuraoke-kami-mpv-*.sock"}, QDir::System | QDir::Files)) {
        const QString pid = old.section('-', -1).section('.', 0, 0);
        if (!QFileInfo::exists("/proc/" + pid))
            QFile::remove(run + "/" + old);
    }
    m_process = new QProcess(this);
    m_process->setStandardOutputFile(QProcess::nullDevice());
    m_process->setStandardErrorFile(QProcess::nullDevice());
    QDir().mkpath(Paths::stateDir());
    QStringList args{"--idle=yes", "--no-video", "--no-terminal", "--pause", "--audio-display=no", "--volume-max=130",
                     "--input-ipc-server=" + m_path, "--log-file=" + Paths::stateDir() + "/mpv.log", "--msg-level=all=warn"};
    args += qEnvironmentVariable("KURAOKE_MPV_OPTS").split(' ', Qt::SkipEmptyParts);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            m_retry.stop();
            emit failed("mpv is not installed: sudo pacman -S mpv");
        }
    });
    connect(m_process, &QProcess::finished, this, [this] {
        if (!m_ready) {
            m_retry.stop();
            emit failed("mpv did not start");
        }
    });
    m_process->start("mpv", args);
    m_attempts = 0;
    m_retry.start();
}

void Mpv::connectTo(const QString &path) {
    m_path = path;
    m_attempts = 0;
    m_retry.start();
    tryConnect();
}

void Mpv::tryConnect() {
    if (m_socket.state() != QLocalSocket::UnconnectedState)
        return;
    if (++m_attempts > 60) {
        m_retry.stop();
        emit failed("mpv did not start");
        return;
    }
    m_socket.connectToServer(m_path);
}

void Mpv::send(const QJsonObject &message) {
    m_socket.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + "\n");
}

void Mpv::command(const QJsonArray &args, Reply reply) {
    const int id = ++m_nextId;
    if (reply) {
        m_pending.insert(id, reply);
        QTimer::singleShot(CommandTimeoutMs, this, [this, id] {
            if (const Reply r = m_pending.take(id))
                r({}, "mpv not answering");
        });
    }
    const QJsonObject message{{"command", args}, {"request_id", id}};
    if (m_ready)
        send(message);
    else
        m_queued.append(message);
}

void Mpv::set(const QString &name, const QJsonValue &value, Reply reply) {
    command({"set_property", name, value}, std::move(reply));
}

void Mpv::observe(const QString &name) {
    if (!m_observed.contains(name))
        m_observed << name;
    command({"observe_property", int(m_observed.indexOf(name)) + 1, name});
}

void Mpv::readLines() {
    m_buffer += m_socket.readAll();
    int nl;
    while ((nl = int(m_buffer.indexOf('\n'))) >= 0) {
        const QByteArray line = m_buffer.left(nl);
        m_buffer.remove(0, nl + 1);
        const QJsonObject m = QJsonDocument::fromJson(line).object();
        if (m.isEmpty())
            continue;
        if (m.contains("request_id") && !m.contains("event")) {
            if (const Reply r = m_pending.take(m.value("request_id").toInt())) {
                const QString error = m.value("error").toString();
                r(m.value("data"), error == "success" ? QString() : error);
            }
            continue;
        }
        const QString event = m.value("event").toString();
        if (event == "property-change")
            emit propertyChanged(m.value("name").toString(), m.value("data"));
        else if (event == "file-loaded")
            emit fileLoaded();
        else if (event == "end-file")
            emit endFile(m.value("reason").toString());
    }
}

void Mpv::close() {
    m_retry.stop();
    m_ready = false;
    if (m_socket.state() == QLocalSocket::ConnectedState) {
        send({{"command", QJsonArray{"quit"}}});
        m_socket.flush();
        m_socket.disconnectFromServer();
    }
    if (m_process) {
        m_process->disconnect(this);
        if (m_process->state() != QProcess::NotRunning && !m_process->waitForFinished(1000)) {
            m_process->terminate();
            if (!m_process->waitForFinished(1000))
                m_process->kill();
        }
        QFile::remove(m_path);
        m_process = nullptr; // a child: deleted with us
    }
}

// ================================================================ preparing a song

namespace Player {

QString graph(const QMap<QString, int> &layers, bool melody, bool chorus, int key) {
    QList<QPair<QString, int>> vols{{"base", 1}};
    if (layers.value("melody")) vols.append({"melody", melody ? 1 : 0});
    if (layers.value("chorus")) vols.append({"chorus", chorus ? 1 : 0});
    QStringList parts;
    QString mix;
    for (int i = 0; i < vols.size(); ++i) {
        parts << QString("[aid%1]volume=%2[s%3]").arg(layers.value(vols[i].first, 1)).arg(vols[i].second).arg(i);
        mix += QString("[s%1]").arg(i);
    }
    mix += QString("amix=inputs=%1:normalize=0").arg(vols.size());
    const QString tail = key ? QString("rubberband=pitch=%1").arg(std::pow(2.0, key / 12.0), 0, 'f', 5) : QString("anull");
    parts << mix + "," + tail + "[ao]";
    return parts.join(';');
}

QString findSoundfont(const QJsonObject &cfg) {
    const QString chosen = cfg.value("soundfont").toString();
    if (!chosen.isEmpty() && QFileInfo(chosen).isFile())
        return chosen;
    const QString home = QDir::homePath();
    const QList<QPair<QString, QString>> globs{
        {"/usr/share/soundfonts", "*.sf2"}, {"/usr/share/soundfonts", "*.sf3"}, {"/usr/share/sounds/sf2", "*.sf2"},
        {home + "/.local/share/soundfonts", "*.sf2"}, {home + "/.local/share/soundfonts", "*.sf3"}};
    for (const auto &[dir, pattern] : globs) {
        QStringList hits = QDir(dir).entryList({pattern}, QDir::Files | QDir::Hidden | QDir::CaseSensitive, QDir::Name);
        if (!hits.isEmpty())
            return dir + "/" + hits.first();
    }
    fail("No SoundFont found for MIDI. Install one: sudo pacman -S soundfont-fluid");
}

QString sibling(const QString &path, const QStringList &exts) {
    const QFileInfo p(path);
    const QString want = Library::stem(p.fileName()).toLower();
    QStringList names = p.dir().entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &f : names)
        if (Library::stem(f).toLower() == want && exts.contains(Library::suffix(f).toLower()))
            return p.dir().filePath(f);
    return {};
}

Prepared prepare(const QVariantMap &song, const QJsonObject &cfg) {
    const QString path = song.value("path").toString(), kind = song.value("kind").toString();
    Prepared out;
    out.audio = path;
    out.layers.insert("base", 1);
    if (kind == "audio") {
        out.lyrics = lrcLines(path);
    } else if (kind == "video") {
        out.video = path;
        out.lyrics = lrcLines(path);
        if (audioStreams(path) >= 2) // classic karaoke video: track 1 backing, track 2 guide vocal
            out.layers.insert("melody", 2);
    } else if (kind == "cdg") {
        out.cdg = path;
        out.audio = sibling(path, AudioExt);
        if (out.audio.isEmpty())
            fail("CDG has no matching audio file");
    } else if (kind == "midi") {
        const QString sf = findSoundfont(cfg);
        QString error;
        const Lyrics::Smf smf = Lyrics::readSmf(readBytes(path), &error);
        if (!error.isEmpty())
            fail(error);
        out.lyrics = Lyrics::midiLyrics(smf);
        auto render = [&](const QString &tmp) {
            const auto parts = Lyrics::splitMidi(smf, Lyrics::midiGroups(smf.tracks));
            Groups wavs;
            QStringList temp;
            auto cleanup = [&] { for (const QString &f : temp) QFile::remove(f); };
            try {
                for (const QString g : {"base", "melody", "chorus"}) {
                    if (!parts.contains(g))
                        continue;
                    const QString mid = tmp + "." + g + ".mid", wav = tmp + "." + g + ".wav";
                    temp << mid << wav;
                    QFile f(mid);
                    if (!f.open(QIODevice::WriteOnly) || f.write(parts.value(g)) != parts.value(g).size())
                        fail("cannot write " + mid);
                    f.close();
                    run({"fluidsynth", "-ni", "-q", "-g", "0.7", "-r", "44100", "-T", "wav", "-F", wav, sf, mid});
                    wavs.append({g, {wav}});
                }
                const auto layers = mixStems(tmp, wavs);
                cleanup();
                return layers;
            } catch (...) {
                cleanup();
                throw;
            }
        };
        const auto [audio, layers] = cached("midi", render, {path, pyFloat(mtime(path)), sf});
        out.audio = audio;
        out.layers = layers;
    } else if (kind == "chorus") {
        prepareChorus(path, out);
    } else {
        fail("unknown song kind " + kind);
    }
    return out;
}

} // namespace Player
