#include "doctor.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QStandardPaths>
#include <stdexcept>

#include "library.h"
#include "log.h"
#include "paths.h"
#include "player.h"
#include "proc.h"
#include "whisper.h"

namespace Doctor {

namespace {

constexpr int ErrorLines = 12;

// The first line a tool prints about itself (its version), at most 70 characters.
QString firstLine(const QStringList &cmd) {
    const Proc::Result r = Proc::run(cmd, 5000);
    if (!r.started || r.timedOut)
        return {};
    const QString text = QString::fromUtf8(r.out.trimmed().isEmpty() ? r.err : r.out).trimmed();
    return text.section('\n', 0, 0).left(70);
}

// "Artist - Title" of the engine's song, whether it comes as a row or as text.
QString songText(const QVariant &song) {
    if (song.typeId() == QMetaType::QVariantMap) {
        const QVariantMap m = song.toMap();
        const QString artist = m.value("artist").toString(), title = m.value("title").toString();
        return artist.isEmpty() ? title : artist + " - " + title;
    }
    return song.toString();
}

} // namespace

QList<Check> checks(const QJsonObject &cfg, const QVariantMap &engineState) {
    QList<Check> out;
    auto ok = [&](const QString &name, const QString &detail) { out.append({name, true, detail}); };
    auto bad = [&](const QString &name, const QString &detail) { out.append({name, false, detail}); };
    auto warn = [&](const QString &name, const QString &detail) { out.append({name, false, detail, true}); };

    // the tools songs need
    for (const auto &[tool, flag] : {std::pair{"mpv", "--version"}, {"ffmpeg", "-version"}, {"ffprobe", "-version"},
                                     {"fluidsynth", "--version"}}) {
        if (QStandardPaths::findExecutable(tool).isEmpty())
            bad(tool, QString("missing: sudo pacman -S %1").arg(tool));
        else
            ok(tool, firstLine({tool, flag}));
    }
    try {
        ok("SoundFont (MIDI)", Player::findSoundfont(cfg));
    } catch (const std::runtime_error &e) {
        warn("SoundFont (MIDI)", QString::fromUtf8(e.what()));
    }
    const QString setup = Whisper::setupScript();
    ok("speech recognition", Whisper::available(cfg)
                                 ? QString("ready (%1)").arg(Whisper::python(cfg))
                                 : QString("optional, not installed: %1 (times lyrics from the audio)")
                                       .arg(setup.isEmpty() ? "setup-whisper" : setup));

    // the song book
    Library::Db db;
    if (!db.isOpen()) {
        bad("song book", "database error: " + db.error());
    } else {
        const qint64 total = Library::facets().value("total").toLongLong();
        if (total) {
            ok("song book", QString("%1 songs").arg(total));
            Library::Query q;
            q.missing = true;
            q.limit = 100000;
            int without = 0, suspect = 0;
            for (const QVariant &row : Library::query(q).first) {
                const QString lyrics = row.toMap().value("lyrics").toString();
                without += lyrics == "none";
                suspect += lyrics == "suspect";
            }
            const QString detail = QString("%1 songs without lyrics, %2 suspect").arg(without).arg(suspect);
            if (without || suspect)
                warn("lyrics", detail);
            else
                ok("lyrics", detail);
        } else {
            warn("song book", "empty: Settings -> add a folder -> Scan");
            ok("lyrics", "no songs yet");
        }
    }
    for (const QJsonValue &v : cfg.value("folders").toArray()) {
        const QJsonObject fo = v.toObject();
        const QString path = fo.value("path").toString();
        if (QFileInfo(path).isDir())
            ok("folder", QString("%1 (start %2)").arg(path, QString::number(fo.value("start").toInteger())));
        else
            bad("folder", path + " does not exist");
    }

    // the running engine, when there is one
    if (!engineState.isEmpty()) {
        const QString error = engineState.value("error").toString();
        const QString song = songText(engineState.value("song"));
        QString detail = engineState.value("phase").toString();
        if (!song.isEmpty())
            detail += ": " + song;
        if (!error.isEmpty())
            detail += (detail.isEmpty() ? "" : ", ") + QString("error: ") + error;
        if (!engineState.value("ready").toBool())
            bad("player", "mpv not ready" + (detail.isEmpty() ? QString() : " (" + detail + ")"));
        else if (!error.isEmpty())
            warn("player", detail);
        else
            ok("player", detail);
    }

    const QStringList errs = Log::tail(ErrorLines, true);
    if (errs.isEmpty())
        ok("recent errors", "none in the log");
    else
        warn("recent errors", "see " + Paths::logFile());
    return out;
}

QString report(const QJsonObject &cfg, const QVariantMap &engineState) {
    QStringList text;
    for (const Check &c : checks(cfg, engineState)) {
        const QString mark = c.ok ? "  ok " : c.warn ? " warn" : " FAIL";
        text << QString("%1  %2 %3").arg(mark, c.name.leftJustified(20), c.detail);
    }
    const QStringList errs = Log::tail(ErrorLines, true);
    if (!errs.isEmpty()) {
        text << "" << "last errors:";
        for (const QString &e : errs)
            text << "  " + e;
    }
    text << "" << "log: " + Paths::logFile();
    return text.join('\n');
}

} // namespace Doctor
