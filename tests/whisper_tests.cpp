// Speech recognition, without faster-whisper: a shell script stands in for
// the venv's python and prints a hand-made transcript. Expected texts are what
// the Python Kuraoke Kami's whisper.time_song made with the same stand-in and
// the same files. Needs ffmpeg (as the existing tests do).

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QtTest>
#include <stdexcept>

#include "paths.h"
#include "testutil.h"
#include "whisper.h"

using testutil::readFile;
using testutil::writeFile;

namespace {

const QByteArray FakePython = R"SH(#!/bin/sh
# A stand-in for the speech-recognition venv's python.
here="$(dirname "$0")"
if [ "$1" = "-c" ]; then
    [ -e "$here/noimport" ] && exit 1
    exit 0
fi
shift
printf '%s\n' "$@" > "$here/args"
if [ -e "$here/fail" ]; then
    echo "Traceback (most recent call last):" >&2
    echo "RuntimeError: model broke" >&2
    exit 1
fi
cat "$here/transcript.json"
)SH";

const QByteArray Transcript = R"({"language": "en", "segments": [
 {"start": 0.5, "end": 2.0, "text": "Hello world", "words": [{"w": " Hello", "s": 0.5, "e": 0.9}, {"w": " world", "s": 1.0, "e": 1.4}]},
 {"start": 2.0, "end": 2.9, "text": "second lime", "words": [{"w": " second", "s": 2.0, "e": 2.3}, {"w": " lime", "s": 2.4, "e": 2.8}]}]})";

bool ffmpeg(const QStringList &args) {
    QProcess p;
    p.start("ffmpeg", QStringList{"-v", "error", "-y"} + args);
    return p.waitForFinished(60000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

} // namespace

class WhisperTests : public QObject {
    Q_OBJECT

    std::unique_ptr<testutil::IsolatedHome> home;
    QString dir, fake;
    QJsonObject cfg;

    QStringList args() const { return QString::fromUtf8(readFile(dir + "/fake/args")).split('\n', Qt::SkipEmptyParts); }

private slots:
    void init() {
        home = std::make_unique<testutil::IsolatedHome>();
        dir = home->path();
        fake = dir + "/fake/python";
        QVERIFY(writeFile(fake, FakePython));
        QFile(fake).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(writeFile(dir + "/fake/transcript.json", Transcript));
        cfg = QJsonObject{{"whisper_python", fake}, {"whisper_model", "small"}};
    }
    void cleanup() { home.reset(); }

    void pythonDefaultsToTheVenv() {
        QCOMPARE(Whisper::python({}), Paths::dataDir() + "/whisper/bin/python");
        QCOMPARE(Whisper::python({{"whisper_python", "~/venv/bin/python"}}), QDir::homePath() + "/venv/bin/python");
        QCOMPARE(Whisper::python(cfg), fake);
    }

    void scriptsAreFound() {
        QVERIFY(Whisper::runner().endsWith("/share/kurakami/whisper_words.py"));
        QVERIFY(QFileInfo(Whisper::runner()).isFile());
        QVERIFY(Whisper::setupScript().endsWith("/share/kurakami/setup-whisper"));
        QVERIFY(QFileInfo(Whisper::setupScript()).isFile());
    }

    void availableOnlyWhenFasterWhisperImports() {
        QVERIFY(Whisper::available(cfg));
        QVERIFY(!Whisper::available({})); // no venv in the isolated home
        QVERIFY(!Whisper::available({{"whisper_python", dir + "/nowhere/python"}}));
        writeFile(dir + "/fake/noimport", "");
        QVERIFY(!Whisper::available(cfg));
    }

    void transcribePassesSongLanguageAndModel() {
        QString language;
        const QJsonArray segments = Whisper::transcribe(cfg, dir + "/a song.mp3", "it", &language);
        QCOMPARE(segments.size(), 2);
        QCOMPARE(segments[1].toObject().value("text").toString(), QString("second lime"));
        QCOMPARE(language, QString("en"));
        QCOMPARE(args(), QStringList({dir + "/a song.mp3", "it", "small"}));
        cfg.insert("whisper_model", "");
        Whisper::transcribe(cfg, dir + "/x.mp3", "");
        QCOMPARE(args(), QStringList({dir + "/x.mp3", "auto", "small"})); // blank: the defaults
    }

    void transcribeFailuresCarryTheLastErrorLine() {
        writeFile(dir + "/fake/fail", "");
        try {
            Whisper::transcribe(cfg, dir + "/x.mp3");
            QFAIL("no exception");
        } catch (const std::runtime_error &e) {
            QCOMPARE(QString(e.what()), QString("RuntimeError: model broke"));
        }
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, Whisper::transcribe({{"whisper_python", dir + "/nowhere/python"}}, dir + "/x.mp3"));
        QFile::remove(dir + "/fake/fail");
        writeFile(dir + "/fake/transcript.json", "not json");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, Whisper::transcribe(cfg, dir + "/x.mp3"));
    }

    void tagLyricsReadsTheFirstLyricsTag() {
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1", "-metadata", "LYRICS=First tag line\nSecond tag line",
                        "-metadata", "lyrics-eng=other", dir + "/tagged.flac"}));
        QCOMPARE(Whisper::tagLyrics(dir + "/tagged.flac"), QString("First tag line\nSecond tag line"));
        // ffprobe's order, not the alphabet: lyrics-zzz is printed first
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1", "-metadata", "lyrics-zzz=zzz words", "-metadata",
                        "UNSYNCEDLYRICS=unsynced words", dir + "/order.flac"}));
        QCOMPARE(Whisper::tagLyrics(dir + "/order.flac"), QString("zzz words"));
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1", dir + "/plain.mp3"}));
        QCOMPARE(Whisper::tagLyrics(dir + "/plain.mp3"), QString());
        QCOMPARE(Whisper::tagLyrics(dir + "/missing.mp3"), QString());
    }

    void timeSongTimesTheKnownWords() {
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=3", dir + "/song.mp3"}));
        writeFile(dir + "/song.lrc", "[ar:A]\n[offset:+500]\n[00:01.00] Hello world\n[00:02.00] Second line\n");
        cfg.insert("whisper_model", "tiny");
        const auto t = Whisper::timeSong(cfg, {{"path", dir + "/song.mp3"}, {"artist", "Singer"}, {"title", "Song"}}, "en");
        QCOMPARE(t.lrc, QString("[ar:Singer]\n[ti:Song]\n[length:00:03]\n"
                                "[re:timed by speech recognition (en), 75% of words heard]\n"
                                "[00:00.50]<00:00.50>Hello <00:01.00>world\n[00:02.00]<00:02.00>Second <00:02.40>line\n"));
        QCOMPARE(t.what, QString("timed"));
        QCOMPARE(t.share, 0.75);
        QCOMPARE(args(), QStringList({dir + "/song.mp3", "en", "tiny"}));
    }

    void timeSongFallsBackToTagLyrics() {
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1", "-metadata", "lyrics=mp3 words", dir + "/t.mp3"}));
        const auto t = Whisper::timeSong(cfg, {{"path", dir + "/t.mp3"}, {"artist", QVariant()}, {"title", "T"}});
        QCOMPARE(t.lrc, QString("[ar:]\n[ti:T]\n[length:00:01]\n[re:timed by speech recognition (en), 0% of words heard]\n"
                                "[00:00.00]<00:00.00>mp3 <00:01.60>words\n"));
        QCOMPARE(t.what, QString("timed"));
        QCOMPARE(t.share, 0.0);
    }

    void timeSongTranscribesASongWithoutLyrics() {
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=3", dir + "/plain.mp3"}));
        const auto t = Whisper::timeSong(cfg, {{"path", dir + "/plain.mp3"}, {"artist", "Singer"}, {"title", "Plain"}});
        QCOMPARE(t.lrc, QString("[ar:Singer]\n[ti:Plain]\n[length:00:03]\n"
                                "[re:transcribed by speech recognition (en): words may be wrong]\n"
                                "[00:00.50]<00:00.50>Hello<00:01.00> world\n[00:02.00]<00:02.00>second<00:02.40> lime\n"));
        QCOMPARE(t.what, QString("transcribed"));
        QCOMPARE(t.share, 1.0);
    }

    void timeSongNeedsSinging() {
        writeFile(dir + "/fake/transcript.json", R"({"language": "en", "segments": [{"start": 0, "end": 1, "text": "", "words": []}]})");
        try {
            Whisper::timeSong(cfg, {{"path", dir + "/none.mp3"}});
            QFAIL("no exception");
        } catch (const std::runtime_error &e) {
            QCOMPARE(QString(e.what()), QString("no singing recognised"));
        }
    }
};

QTEST_MAIN(WhisperTests)
#include "whisper_tests.moc"
