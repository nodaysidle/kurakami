#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QTextStream>
#include <cstdio>
#include <stdexcept>
#include <unistd.h>

#include "config.h"
#include "doctor.h"
#include "importer.h"
#include "library.h"
#include "log.h"
#include "lrclib.h"
#include "paths.h"
#include "whisper.h"

namespace Cli {
namespace {

void out(const QString &text) {
    std::fputs(qPrintable(text + "\n"), stdout);
    std::fflush(stdout);
}

const char *Usage = R"(Usage: kurakami [command]

With no command, opens the karaoke screen.

  --doctor          check the tools, the song book and recent errors
  --logs            the last 80 lines of the log
  --scan            index new and changed songs in the song folders
  --setup-whisper   install speech recognition for lyrics timing (about 1 GB)
  import [inbox]    move downloaded songs into the song book (default ~/Downloads)
      --dest DIR      where to (default: the first song folder)
      --lang CODE     language of DIR, if it is new to the song book
      --country CODE  country of DIR, likewise
      --copy          copy instead of move
      --no-lyrics     don't look up lyrics on lrclib.net
      --dry-run       only show what would happen
      --yes           don't ask first
  fetch-lrc [dir]   look up timed lyrics for songs with none (default: every song folder)
  --version, --help)";

// Indexes the song folders, keeping offsets with renamed songs. -1 on failure.
int scan(QJsonObject &cfg) {
    QList<QPair<QString, QString>> renamed;
    QString error;
    const int count = Library::scan(cfg, false, {}, [&](const QString &from, const QString &to) { renamed.append({from, to}); }, &error);
    if (count < 0) {
        out("scan failed: " + error);
        return -1;
    }
    if (Config::moveOffsets(cfg, renamed) && !Config::save(cfg, &error))
        out("could not save the config: " + error);
    return count;
}

int import(const QStringList &args) {
    QString inbox = "~/Downloads", dest, lang, country;
    bool copy = false, lyrics = true, dryRun = false, yes = false;
    for (int i = 0; i < args.size(); ++i) {
        const QString &a = args[i];
        auto value = [&](QString *into) {
            if (i + 1 >= args.size())
                throw std::invalid_argument(qPrintable(a + " needs a value"));
            *into = args[++i];
        };
        if (a == "--dest")
            value(&dest);
        else if (a == "--lang")
            value(&lang);
        else if (a == "--country")
            value(&country);
        else if (a == "--copy")
            copy = true;
        else if (a == "--no-lyrics")
            lyrics = false;
        else if (a == "--dry-run")
            dryRun = true;
        else if (a == "--yes")
            yes = true;
        else if (a.startsWith("--"))
            throw std::invalid_argument(qPrintable("unknown option " + a));
        else
            inbox = a;
    }
    QJsonObject cfg = Config::load();
    inbox = QFileInfo(Paths::expandUser(inbox)).absoluteFilePath();
    dest = QFileInfo(dest.isEmpty() ? Importer::defaultDest(cfg) : Paths::expandUser(dest)).absoluteFilePath();
    if (!QFileInfo(inbox).isDir()) {
        out("no such folder: " + inbox);
        return 1;
    }
    QStringList skipped;
    const QList<Importer::Group> groups = Importer::plan(inbox, &skipped);
    out(inbox + "  ->  " + dest + "\n");
    for (const Importer::Group &g : groups) {
        QStringList exts;
        if (!g.dir)
            for (const QString &f : g.files)
                if (const QString e = Library::suffix(f).toLower(); !exts.contains(e))
                    exts << e;
        exts.sort();
        out("  " + g.name + "   [" + (exts.isEmpty() ? QString("folder") : exts.join(",")) + "]");
    }
    for (const QString &s : skipped)
        out("  ?? " + QFileInfo(s).fileName() + "   (no 'Artist - Title' in the name or tags: rename it, then run again)");
    if (groups.isEmpty()) {
        out("Nothing to import.");
        return 0;
    }
    bool go = yes;
    if (!dryRun && !yes && isatty(fileno(stdin))) {
        std::printf("\n%s %lld song(s)? [y/N] ", copy ? "Copy" : "Move", qlonglong(groups.size()));
        std::fflush(stdout);
        go = QTextStream(stdin).readLine().trimmed().toLower() == "y";
    }
    if (dryRun || !go) {
        out("\nNothing changed.");
        return 0;
    }
    const QStringList done = Importer::importGroups(groups, dest, copy, lyrics, &cfg, [](const QString &line) { out(line); });
    if (Importer::ensureFolder(cfg, dest, lang, country))
        out(QString("registered %1 (start number %2)").arg(dest).arg(cfg.value("folders").toArray().last().toObject().value("start").toInteger()));
    if (scan(cfg) < 0)
        return 1;
    out("\nNow in the song book:");
    Library::Query q;
    q.limit = 1000000;
    for (const QVariant &row : Library::query(q).first) {
        const QVariantMap r = row.toMap();
        for (const QString &name : done)
            if (r.value("path").toString().startsWith(dest + "/" + name)) {
                out(QString("  %1  %2 - %3  [%4]").arg(r.value("number").toString(), r.value("artist").toString(),
                                                     r.value("title").toString(), r.value("kind").toString()));
                break;
            }
    }
    out("(an open Kurakami sees them by itself)");
    return 0;
}

int fetchLrc(const QStringList &args) {
    QJsonObject cfg = Config::load();
    QStringList folders;
    for (const QString &a : args)
        folders << Paths::expandUser(a);
    if (folders.isEmpty())
        for (const QJsonValue &f : cfg.value("folders").toArray())
            if (const QString p = f.toObject().value("path").toString(); !p.isEmpty())
                folders << Paths::expandUser(p);
    if (folders.isEmpty()) {
        out("no song folders yet: add one in Settings, or name one");
        return 1;
    }
    int saved = 0;
    for (const QString &folder : folders) {
        QStringList files;
        QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            files << it.next();
        std::sort(files.begin(), files.end(), Library::pyLess);
        for (const QString &path : files) {
            const QFileInfo f(path);
            const QString ext = "." + f.suffix().toLower();
            if (!(Library::audioExts().contains(ext) || Library::videoExts().contains(ext)) || !Library::lrcFor(path).isEmpty())
                continue;
            // Chorus folders carry their lyrics and CD+G draws them: neither needs an .lrc.
            if (QFileInfo::exists(f.dir().filePath("song.ini")) || QFileInfo::exists(f.dir().filePath(f.completeBaseName() + ".cdg")))
                continue;
            const auto [title, artist] = Library::splitName(f.completeBaseName());
            const auto [text, info] = Lrclib::find(artist, title, Lrclib::length(path));
            out(f.fileName() + ": " + (text.isEmpty() ? info : "saved (" + info + ")"));
            if (text.isEmpty())
                continue;
            QString error;
            if (!Library::writeLrc(Library::lrcTarget(path), text, &error)) {
                out("  could not write the lyrics: " + error);
                continue;
            }
            Library::refresh(path);
            ++saved;
        }
    }
    if (saved)
        out(QString("\n%1 saved; an open Kurakami shows them on the next play").arg(saved));
    return 0;
}

int setupWhisper() {
    const QString script = Whisper::setupScript();
    if (script.isEmpty()) {
        out("setup-whisper is missing: reinstall Kurakami");
        return 1;
    }
    QProcess p;
    p.setProcessChannelMode(QProcess::ForwardedChannels);
    p.setInputChannelMode(QProcess::ForwardedInputChannel);
    p.start(script, {});
    if (!p.waitForStarted()) {
        out("could not run " + script + ": " + p.errorString());
        return 1;
    }
    p.waitForFinished(-1);
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : 1;
}

const QStringList Commands{"--help", "-h", "--version", "--doctor", "--logs", "--scan", "--setup-whisper", "import", "fetch-lrc"};

} // namespace

bool handles(const QStringList &args) {
    // Qt's own options have one dash (-platform, -reverse): those go to the app.
    return !args.isEmpty() && (Commands.contains(args.first()) || args.first().startsWith("--"));
}

std::optional<int> run(const QStringList &args) {
    if (args.isEmpty())
        return std::nullopt;
    const QString cmd = args.first();
    const QStringList rest = args.mid(1);
    try {
        if (cmd == "--help" || cmd == "-h") {
            out(Usage);
            return 0;
        }
        if (cmd == "--version") {
            out("kurakami " + QCoreApplication::applicationVersion());
            return 0;
        }
        if (cmd == "--doctor") {
            out(Doctor::report(Config::load()));
            return 0;
        }
        if (cmd == "--logs") {
            const QStringList lines = Log::tail(80);
            out(lines.isEmpty() ? "(no log yet: " + Paths::logFile() + ")" : lines.join("\n"));
            return 0;
        }
        if (cmd == "--scan") {
            QJsonObject cfg = Config::load();
            const int count = scan(cfg);
            if (count < 0)
                return 1;
            out(QString("%1 songs in the book").arg(count));
            return 0;
        }
        if (cmd == "--setup-whisper")
            return setupWhisper();
        if (cmd == "import")
            return import(rest);
        if (cmd == "fetch-lrc")
            return fetchLrc(rest);
    } catch (const std::exception &e) {
        out(QString("error: %1").arg(QString::fromUtf8(e.what())));
        return 1;
    }
    if (cmd.startsWith("--")) {
        out("unknown option " + cmd + "\n");
        out(Usage);
        return 2;
    }
    return std::nullopt;
}

} // namespace Cli
