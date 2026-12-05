// The --doctor health check, on an isolated home: the tools, the song book
// and its lyrics, the folders, the engine row and the last errors. There is
// no Python suite for it; the rows and wording follow the Python doctor.py.

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtTest>

#include "doctor.h"
#include "library.h"
#include "paths.h"
#include "testutil.h"

using testutil::writeFile;

namespace {

const Doctor::Check *row(const QList<Doctor::Check> &checks, const QString &name) {
    for (const Doctor::Check &c : checks)
        if (c.name == name)
            return &c;
    return nullptr;
}

QStringList names(const QList<Doctor::Check> &checks) {
    QStringList out;
    for (const Doctor::Check &c : checks)
        out << c.name;
    return out;
}

} // namespace

class DoctorTests : public QObject {
    Q_OBJECT

    std::unique_ptr<testutil::IsolatedHome> home;
    QString songs;
    QJsonObject cfg;

private slots:
    void init() {
        home = std::make_unique<testutil::IsolatedHome>();
        songs = home->path() + "/songs";
        writeFile(songs + "/Abba - Waterloo.mp3", "x");
        writeFile(songs + "/Abba - Waterloo.lrc", "[00:01.00]<00:01.00>My <00:02.00>my\n");
        writeFile(songs + "/Zed - Song.mp3", "x");
        writeFile(songs + "/Odd - Sync.mp3", "x");
        writeFile(songs + "/Odd - Sync.lrc", "[kk:suspect]\n[00:01.00] a\n");
        writeFile(songs + "/Rico - Kanta.mid", "x");
        cfg = QJsonObject{{"folders", QJsonArray{QJsonObject{{"path", songs}, {"start", 10000}, {"lang", ""}, {"country", ""}},
                                                 QJsonObject{{"path", home->path() + "/gone"}, {"start", 20000}}}},
                          {"soundfont", ""}};
    }
    void cleanup() { home.reset(); }

    void rowsOfAnEmptyBook() {
        const auto checks = Doctor::checks(QJsonObject{{"folders", QJsonArray()}});
        QCOMPARE(names(checks), QStringList({"mpv", "ffmpeg", "ffprobe", "fluidsynth", "SoundFont (MIDI)",
                                             "speech recognition", "song book", "lyrics", "recent errors"}));
        const auto *book = row(checks, "song book");
        QVERIFY(!book->ok && book->warn);
        QCOMPARE(book->detail, QString("empty: Settings -> add a folder -> Scan"));
        QVERIFY(row(checks, "lyrics")->ok);
        QCOMPARE(row(checks, "lyrics")->detail, QString("no songs yet"));
        QVERIFY(row(checks, "recent errors")->ok);
        QCOMPARE(row(checks, "recent errors")->detail, QString("none in the log"));
        // ffmpeg and ffprobe are installed wherever these tests run
        QVERIFY(row(checks, "ffprobe")->ok);
        QVERIFY2(row(checks, "ffprobe")->detail.startsWith("ffprobe version"), qPrintable(row(checks, "ffprobe")->detail));
        QVERIFY(row(checks, "ffmpeg")->detail.size() <= 70);
        const auto *speech = row(checks, "speech recognition");
        QVERIFY(speech->ok); // optional: never a failure
        QVERIFY2(speech->detail.startsWith("optional, not installed: ") && speech->detail.endsWith("setup-whisper (times lyrics from the audio)"),
                 qPrintable(speech->detail));
    }

    void songBookLyricsAndFolders() {
        QString error;
        QCOMPARE(Library::scan(cfg, false, {}, {}, &error), 4);
        const auto checks = Doctor::checks(cfg);
        QCOMPARE(row(checks, "song book")->detail, QString("4 songs"));
        QVERIFY(row(checks, "song book")->ok);
        const auto *lyrics = row(checks, "lyrics");
        QVERIFY(!lyrics->ok && lyrics->warn);
        QCOMPARE(lyrics->detail, QString("1 songs without lyrics, 1 suspect"));
        QList<const Doctor::Check *> folders;
        for (const auto &c : checks)
            if (c.name == "folder")
                folders << &c;
        QCOMPARE(folders.size(), 2);
        QVERIFY(folders[0]->ok);
        QCOMPARE(folders[0]->detail, songs + " (start 10000)");
        QVERIFY(!folders[1]->ok && !folders[1]->warn);
        QCOMPARE(folders[1]->detail, home->path() + "/gone does not exist");
    }

    void missingToolsSayHowToInstallThem() {
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", QFile::encodeName(home->path() + "/empty-bin"));
        const auto checks = Doctor::checks(QJsonObject{{"folders", QJsonArray()}});
        qputenv("PATH", path);
        for (const char *tool : {"mpv", "ffmpeg", "ffprobe", "fluidsynth"}) {
            const auto *c = row(checks, tool);
            QVERIFY(!c->ok && !c->warn);
            QCOMPARE(c->detail, QString("missing: sudo pacman -S %1").arg(tool));
        }
    }

    void soundfontIsAWarning() {
        const auto checks = Doctor::checks(QJsonObject{{"folders", QJsonArray()}, {"soundfont", home->path() + "/x.sf2"}});
        const auto *sf = row(checks, "SoundFont (MIDI)");
        if (sf->ok) { // one is installed on this machine: it is named
            QVERIFY(QFileInfo(sf->detail).isFile());
        } else {
            QVERIFY(sf->warn);
            QVERIFY(sf->detail.startsWith("No SoundFont found for MIDI."));
        }
        writeFile(home->path() + "/x.sf2", "x");
        const auto chosen = Doctor::checks(QJsonObject{{"folders", QJsonArray()}, {"soundfont", home->path() + "/x.sf2"}});
        QCOMPARE(row(chosen, "SoundFont (MIDI)")->detail, home->path() + "/x.sf2");
    }

    void engineRow() {
        const QJsonObject none{{"folders", QJsonArray()}};
        QVERIFY(!row(Doctor::checks(none), "player")); // the command line has no engine
        QVariantMap state{{"phase", "playing"}, {"song", QVariantMap{{"artist", "Abba"}, {"title", "Waterloo"}}},
                          {"error", ""}, {"ready", true}};
        auto c = *row(Doctor::checks(none, state), "player");
        QVERIFY(c.ok);
        QCOMPARE(c.detail, QString("playing: Abba - Waterloo"));
        state["error"] = "cannot play x.mp3";
        state["song"] = QVariant();
        state["phase"] = "idle";
        c = *row(Doctor::checks(none, state), "player");
        QVERIFY(!c.ok && c.warn);
        QCOMPARE(c.detail, QString("idle, error: cannot play x.mp3"));
        state["ready"] = false;
        state["error"] = "";
        c = *row(Doctor::checks(none, state), "player");
        QVERIFY(!c.ok && !c.warn);
        QCOMPARE(c.detail, QString("mpv not ready (idle)"));
    }

    void reportShowsRowsAndTheLastErrors() {
        writeFile(Paths::logFile(), "2026-12-05 14:23:01,123 INFO started\n"
                                    "2026-12-05 14:23:02,456 ERROR song failed: boom\n"
                                    "Traceback line\n"
                                    "2026-12-05 14:23:03,789 INFO fine again\n");
        const QJsonObject none{{"folders", QJsonArray()}};
        const auto *errors = row(Doctor::checks(none), "recent errors");
        QVERIFY(!errors->ok && errors->warn);
        QCOMPARE(errors->detail, "see " + Paths::logFile());
        const QString text = Doctor::report(none);
        const QStringList lines = text.split('\n');
        QVERIFY2(QRegularExpression("^  ok   ffprobe {13} ffprobe version").match(lines[2]).hasMatch(), qPrintable(lines[2]));
        QVERIFY(lines.contains(" warn  song book            empty: Settings -> add a folder -> Scan"));
        QVERIFY(lines.contains(" warn  recent errors        see " + Paths::logFile()));
        QVERIFY(text.contains("\n\nlast errors:\n  2026-12-05 14:23:02,456 ERROR song failed: boom\n  Traceback line\n"));
        QVERIFY(text.endsWith("\n\nlog: " + Paths::logFile()));
    }
};

QTEST_MAIN(DoctorTests)
#include "doctor_tests.moc"
