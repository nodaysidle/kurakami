#include "whisper.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStandardPaths>
#include <cmath>
#include <stdexcept>

#include "align.h"
#include "library.h"
#include "lrclib.h"
#include "paths.h"
#include "proc.h"

namespace Whisper {

namespace {

constexpr int ImportTimeoutMs = 20 * 1000;
constexpr int TranscribeTimeoutMs = 30 * 60 * 1000; // a long song on a slow CPU
constexpr int ProbeTimeoutMs = 20 * 1000;

[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

// Next to the binary first: <prefix>/share/kurakami when installed, and the
// source tree's share/kurakami when run from build/. No build path is
// compiled in, so a package carries no trace of where it was built.
QString locate(const QString &name) {
    QStringList places;
    if (QCoreApplication::instance())
        places << QCoreApplication::applicationDirPath() + "/../share/kurakami/" + name;
    const QString xdg = QStandardPaths::locate(QStandardPaths::GenericDataLocation, "kurakami/" + name);
    if (!xdg.isEmpty())
        places << xdg;
    for (const QString &p : places)
        if (QFileInfo(p).isFile())
            return QDir::cleanPath(p);
    return {};
}

bool hasWords(const QJsonArray &segments) {
    for (const QJsonValue &s : segments)
        if (!s.toObject().value("words").toArray().isEmpty())
            return true;
    return false;
}

} // namespace

QString python(const QJsonObject &cfg) {
    const QString chosen = cfg.value("whisper_python").toString();
    return Paths::expandUser(chosen.isEmpty() ? Paths::dataDir() + "/whisper/bin/python" : chosen);
}

QString runner() { return locate("whisper_words.py"); }
QString setupScript() { return locate("setup-whisper"); }

bool available(const QJsonObject &cfg) {
    const QString py = python(cfg);
    if (!QFileInfo(py).isFile())
        return false;
    return Proc::run({py, "-c", "import faster_whisper"}, ImportTimeoutMs).ok();
}

QJsonArray transcribe(const QJsonObject &cfg, const QString &path, const QString &lang, QString *language) {
    const QString script = runner();
    if (script.isEmpty())
        fail("speech recognition is not installed: whisper_words.py is missing");
    const QString model = cfg.value("whisper_model").toString();
    const Proc::Result r = Proc::run({python(cfg), script, path, lang.isEmpty() ? "auto" : lang,
                                      model.isEmpty() ? "small" : model},
                                     TranscribeTimeoutMs);
    if (!r.started)
        fail("speech recognition is not installed: run setup-whisper");
    if (r.timedOut)
        fail("speech recognition took too long");
    if (!r.ok()) {
        const QString last = r.lastError();
        fail(last.isEmpty() ? "speech recognition failed" : last);
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(r.out, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        fail("speech recognition gave no transcript");
    const QJsonObject res = doc.object();
    if (language) {
        const QJsonValue l = res.value("language");
        *language = l.isString() ? l.toString() : "None"; // what the Python app wrote for a missing one
    }
    return res.value("segments").toArray();
}

QString tagLyrics(const QString &path) {
    const Proc::Result r = Proc::run({"ffprobe", "-v", "error", "-show_entries", "format_tags", "-of", "json", path},
                                     ProbeTimeoutMs);
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(r.out, &error);
    if (!r.started || r.timedOut || error.error != QJsonParseError::NoError)
        return {};
    const QJsonObject tags = doc.object().value("format").toObject().value("tags").toObject();
    // QJsonObject sorts its keys; the first lyrics tag must be the first ffprobe printed.
    const qsizetype from = qMax<qsizetype>(0, r.out.indexOf("\"tags\""));
    QList<QPair<qsizetype, QString>> order;
    for (auto it = tags.begin(); it != tags.end(); ++it) {
        const QByteArray quoted = QJsonDocument(QJsonArray{it.key()}).toJson(QJsonDocument::Compact).chopped(1).mid(1);
        order.append({r.out.indexOf(quoted + ":", from), it.key()});
    }
    std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (const auto &[pos, key] : order) {
        Q_UNUSED(pos)
        const QString k = key.toLower();
        if (k == "lyrics" || k == "unsyncedlyrics" || k.startsWith("lyrics-"))
            return tags.value(key).toString();
    }
    return {};
}

Timed timeSong(const QJsonObject &cfg, const QVariantMap &song, const QString &lang) {
    const QString path = song.value("path").toString();
    const QString old = Library::lrcFor(path);
    QStringList lines = Align::textLines(old.isEmpty() ? QString() : Library::readText(old));
    if (lines.isEmpty())
        lines = Align::textLines(tagLyrics(path));
    QString language;
    const QJsonArray segments = transcribe(cfg, path, lang, &language);
    if (!hasWords(segments))
        fail("no singing recognised");
    const double dur = Lrclib::length(path);
    QStringList head{"[ar:" + song.value("artist").toString() + "]", "[ti:" + song.value("title").toString() + "]"};
    if (dur != 0)
        head << QString::asprintf("[length:%02d:%02d]", int(std::floor(dur / 60)), int(std::fmod(dur, 60)));
    // The times come straight from the audio: an old [offset:] would only shift them off again, so none is kept.
    if (!lines.isEmpty()) {
        const Align::Result r = Align::align(lines, segments);
        // printf rounds a tie to even, like Python's {:.0%}
        head << QString("[re:timed by speech recognition (%1), %2 of words heard]")
                    .arg(language, QString::asprintf("%.0f%%", r.share * 100));
        return {Align::toLrc(head, r.lines), "timed", r.share};
    }
    head << QString("[re:transcribed by speech recognition (%1): words may be wrong]").arg(language);
    return {Align::transcriptLrc(head, segments), "transcribed", 1.0};
}

} // namespace Whisper
