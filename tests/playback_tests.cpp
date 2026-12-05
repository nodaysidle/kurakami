// The engine and Player::prepare with the real tools: mpv (no sound output,
// KURAOKE_MPV_OPTS=--ao=null), ffmpeg and fluidsynth. Files are made here.

#include <QElapsedTimer>
#include <QJsonObject>
#include <QProcess>
#include <QtTest>

#include "config.h"
#include "paths.h"
#include "engine.h"
#include "testutil.h"

using testutil::writeFile;

namespace {
// ffmpeg -f lavfi: `sources` are lavfi inputs, one output stream each.
void makeMedia(const QString &out, const QStringList &args) {
    QProcess p;
    p.start("ffmpeg", QStringList{"-v", "error", "-y"} + args + QStringList{out});
    QVERIFY2(p.waitForFinished(60000) && p.exitCode() == 0, p.readAllStandardError().constData());
}
QVariantMap song(int id, const QString &kind, const QString &path) {
    return {{"id", id}, {"number", 1000 + id}, {"title", "T"}, {"artist", "A"}, {"kind", kind}, {"path", path}, {"lyrics", "none"}};
}
}

class PlaybackTests : public QObject {
    Q_OBJECT
    std::unique_ptr<testutil::IsolatedHome> home;
    QJsonObject cfg;

private slots:
    void init() {
        qputenv("KURAOKE_MPV_OPTS", "--ao=null");
        home = std::make_unique<testutil::IsolatedHome>();
        cfg = Config::defaults();
        cfg["intro"] = 0;
    }
    void cleanup() { home.reset(); }

    void aSongPlaysToTheEndOnRealMpv() {
        const QString mp3 = home->path() + "/songs/Artist - Tone.mp3";
        QDir().mkpath(home->path() + "/songs");
        makeMedia(mp3, {"-f", "lavfi", "-i", "sine=frequency=440:duration=2"});
        writeFile(home->path() + "/songs/Artist - Tone.lrc", "[00:00.50]la la\n[00:01.20]la\n");
        Engine engine(&cfg, [] {});
        QSignalSpy failed(&engine, &Engine::songFailed);
        engine.start();
        QTRY_VERIFY_WITH_TIMEOUT(engine.isReady(), 10000);
        engine.reserve(song(1, "audio", mp3));
        QTRY_COMPARE_WITH_TIMEOUT(engine.phase(), QString("playing"), 10000);
        QCOMPARE(engine.lines().size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(engine.duration() > 1.9, 5000);

        // The clock never runs backwards while the word fill reads it.
        double last = -1, back = 0;
        QElapsedTimer t;
        t.start();
        while (engine.phase() == "playing" && t.elapsed() < 1500) {
            const double now = engine.clock();
            if (last >= 0 && now < last)
                back = std::max(back, last - now);
            last = now;
            QTest::qWait(5);
        }
        qInfo("largest backward step: %.4f s, clock at %.3f s", back, last);
        QVERIFY2(back < 0.03, qPrintable(QString::number(back)));

        QTRY_COMPARE_WITH_TIMEOUT(engine.phase(), QString("idle"), 10000); // eof: the queue is empty
        QCOMPARE(failed.size(), 0);
    }

    void keyTempoAndPauseOnRealMpv() {
        const QString mp3 = home->path() + "/long.mp3";
        makeMedia(mp3, {"-f", "lavfi", "-i", "sine=frequency=440:duration=20"});
        Engine engine(&cfg, [] {});
        QSignalSpy failed(&engine, &Engine::songFailed);
        engine.start();
        QTRY_VERIFY_WITH_TIMEOUT(engine.isReady(), 10000);
        engine.reserve(song(1, "audio", mp3));
        QTRY_COMPARE_WITH_TIMEOUT(engine.phase(), QString("playing"), 10000);
        engine.changeKey(3);
        engine.changeTempo(0.2);
        QTest::qWait(400);
        engine.pause();
        const double at = engine.clock();
        QTest::qWait(300);
        QVERIFY(qAbs(engine.clock() - at) < 0.05);
        engine.pause();
        QTest::qWait(400);
        QVERIFY(engine.clock() > at + 0.2);
        QCOMPARE(engine.phase(), QString("playing"));
        QCOMPARE(failed.size(), 0);
        engine.next();
        QCOMPARE(engine.phase(), QString("idle"));
    }

    void aBrokenFileFailsAndMovesOn() {
        const QString bad = home->path() + "/bad.mp3";
        writeFile(bad, "not audio at all");
        Engine engine(&cfg, [] {});
        engine.start();
        QTRY_VERIFY_WITH_TIMEOUT(engine.isReady(), 10000);
        engine.reserve(song(1, "audio", bad));
        QTRY_COMPARE_WITH_TIMEOUT(engine.phase(), QString("error"), 10000);
        QVERIFY(!engine.error().isEmpty());
    }

    void videoWithTwoAudioTracksHasAMelodyLayer() {
        const QString mp4 = home->path() + "/v.mp4";
        makeMedia(mp4, {"-f", "lavfi", "-i", "testsrc=size=160x120:rate=25:duration=2", "-f", "lavfi", "-i", "sine=duration=2",
                        "-f", "lavfi", "-i", "sine=frequency=880:duration=2", "-map", "0", "-map", "1", "-map", "2", "-shortest"});
        const Prepared p = Player::prepare(song(1, "video", mp4), cfg);
        QCOMPARE(p.audio, mp4);
        QCOMPARE(p.video, mp4);
        QCOMPARE(p.layers.value("melody"), 2);
    }

    void midiRendersOnceThenComesFromTheCache() {
        const QString mid = home->path() + "/song.mid";
        QFile::copy(QString(TEST_DATA) + "/lyrics/song.mid", mid);
        QElapsedTimer t;
        t.start();
        const Prepared first = Player::prepare(song(1, "midi", mid), cfg);
        const qint64 cold = t.restart();
        const Prepared second = Player::prepare(song(1, "midi", mid), cfg);
        const qint64 warm = t.elapsed();
        qInfo("midi render %lld ms, from the cache %lld ms", cold, warm);
        QCOMPARE(second.audio, first.audio);
        QVERIFY(first.audio.startsWith(Paths::cacheDir()));
        QVERIFY(QFileInfo(first.audio).size() > 0);
        QVERIFY(first.layers.contains("base"));
        QVERIFY(!first.lyrics.isEmpty());
        QVERIFY(warm < cold);
    }

    void chorusStemsMixIntoLayers() {
        const QString dir = home->path() + "/Chorus Song";
        QDir().mkpath(dir);
        writeFile(dir + "/song.ini", "[song]\nname = Chorus Song\nartist = A\n");
        makeMedia(dir + "/song.ogg", {"-f", "lavfi", "-i", "sine=frequency=220:duration=1"});
        makeMedia(dir + "/vocals.ogg", {"-f", "lavfi", "-i", "sine=frequency=440:duration=1"});
        makeMedia(dir + "/harmony.ogg", {"-f", "lavfi", "-i", "sine=frequency=660:duration=1"});
        const Prepared p = Player::prepare(song(1, "chorus", dir), cfg);
        QCOMPARE(p.layers.keys(), QStringList({"base", "chorus", "melody"}));
        QVERIFY(QFileInfo(p.audio).size() > 0);
    }
};

QTEST_MAIN(PlaybackTests)
#include "playback_tests.moc"
