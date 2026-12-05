// The engine against a fake mpv: a socket that answers mpv's JSON IPC, so
// the load wait, skips, failures and live controls run without sound.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QtTest>

#include "config.h"
#include "engine.h"
#include "library.h"
#include "testutil.h"

using testutil::writeFile;

// Answers like mpv. `duration` stays unavailable until load() (a file still
// opening); with autoLoad, every loadfile is followed by file-loaded.
class FakeMpv : public QObject {
    Q_OBJECT
public:
    QLocalServer server;
    QLocalSocket *client = nullptr;
    QList<QJsonArray> commands;
    QJsonObject props;
    bool loaded = false;
    bool autoLoad = false;

    explicit FakeMpv(const QString &name) {
        QLocalServer::removeServer(name);
        server.listen(name);
        connect(&server, &QLocalServer::newConnection, this, [this] {
            client = server.nextPendingConnection();
            connect(client, &QLocalSocket::readyRead, this, &FakeMpv::read);
        });
    }
    void event(const QJsonObject &e) { client->write(QJsonDocument(e).toJson(QJsonDocument::Compact) + "\n"); client->flush(); }
    void load() {
        loaded = true;
        event({{"event", "file-loaded"}});
    }
    QJsonArray last(const QString &name) const {
        for (auto it = commands.crbegin(); it != commands.crend(); ++it)
            if ((*it)[0].toString() == name)
                return *it;
        return {};
    }
    QStringList names() const {
        QStringList out;
        for (const QJsonArray &c : commands)
            out << c[0].toString();
        return out;
    }

private:
    void read() {
        while (client->canReadLine()) {
            const QJsonObject m = QJsonDocument::fromJson(client->readLine()).object();
            const QJsonArray c = m.value("command").toArray();
            commands << c;
            QJsonObject reply{{"request_id", m.value("request_id")}, {"error", "success"}};
            const QString name = c[0].toString();
            if (name == "set_property")
                props.insert(c[1].toString(), c[2]);
            else if (name == "get_property") {
                if (c[1].toString() == "duration") {
                    if (loaded) reply["data"] = 120.0; else reply["error"] = "property unavailable";
                } else reply["data"] = props.value(c[1].toString());
            } else if (name == "stop") {
                loaded = false;
            }
            client->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + "\n");
            if (name == "loadfile" && autoLoad)
                load();
        }
        client->flush();
    }
};

class EngineTests : public QObject {
    Q_OBJECT

    std::unique_ptr<testutil::IsolatedHome> home;
    std::unique_ptr<FakeMpv> mpv;
    std::unique_ptr<Engine> engine;
    QJsonObject cfg;
    int saves = 0;

    QVariantMap song(int n, const QString &kind = "audio") {
        return {{"id", n}, {"number", 1000 + n}, {"title", QString("Song %1").arg(n)}, {"artist", "A"},
                {"kind", kind}, {"path", home->path() + QString("/song%1.mp3").arg(n)}, {"lyrics", "none"}};
    }
    // Reserve one song and wait until mpv was asked to load it.
    void reserveAndLoad(int n = 1) {
        engine->reserve(song(n));
        QTRY_VERIFY(mpv->names().contains("loadfile"));
    }

private slots:
    void init() {
        home = std::make_unique<testutil::IsolatedHome>();
        const QString name = QString("kurakami-fake-mpv-%1").arg(QCoreApplication::applicationPid());
        mpv = std::make_unique<FakeMpv>(name);
        cfg = Config::defaults();
        cfg["intro"] = 0;
        saves = 0;
        engine = std::make_unique<Engine>(&cfg, [this] { ++saves; });
        engine->setPreparer([](const QVariantMap &s, const QJsonObject &) {
            Prepared p;
            p.audio = "/x/a.mka";
            p.layers = {{"base", 1}};
            if (s.value("kind") == "midi")
                p.layers = {{"base", 1}, {"melody", 2}, {"chorus", 3}};
            p.lyrics = {{{10, 12, "Hello "}}, {{14, 16, "world "}}};
            return p;
        });
        engine->start(QDir::tempPath() + "/" + name);
        QTRY_VERIFY(engine->isReady());
        QTRY_VERIFY(mpv->names().contains("observe_property"));
        QCOMPARE(mpv->props.value("volume").toInt(), 80);
    }
    void cleanup() {
        engine.reset();
        mpv.reset();
        home.reset();
    }

    void graphMatchesPython() {
        QCOMPARE(Player::graph({{"base", 1}}, false, true, 0), QString("[aid1]volume=1[s0];[s0]amix=inputs=1:normalize=0,anull[ao]"));
        const QString g = Player::graph({{"base", 1}, {"melody", 2}, {"chorus", 3}}, false, true, 2);
        QCOMPARE(g, QString("[aid1]volume=1[s0];[aid2]volume=0[s1];[aid3]volume=1[s2];[s0][s1][s2]amix=inputs=3:normalize=0,rubberband=pitch=1.12246[ao]"));
        QVERIFY(Player::graph({{"base", 1}}, true, true, -12).endsWith("rubberband=pitch=0.50000[ao]"));
    }

    void staysInTheIntroUntilMpvOpensTheFile() {
        reserveAndLoad();
        QCOMPARE(engine->phase(), QString("intro"));
        QCOMPARE(mpv->props.value("pause").toBool(), true);
        QCOMPARE(mpv->last("loadfile"), QJsonArray({"loadfile", "/x/a.mka", "replace"}));
        QVERIFY(mpv->props.value("lavfi-complex").toString().contains("[aid1]"));
        QCOMPARE(engine->lyrics().size(), 2);
        mpv->load();
        QTRY_COMPARE(engine->phase(), QString("playing"));
        QTRY_COMPARE(mpv->props.value("pause").toBool(), false);
        QTRY_COMPARE(mpv->props.value("speed").toDouble(), 1.0);
    }

    void skipDuringTheLoadNeverStartsTheOldSong() {
        reserveAndLoad();
        engine->next(); // queue empty: back to idle
        QCOMPARE(engine->phase(), QString("idle"));
        mpv->load();
        QTest::qWait(200);
        QCOMPARE(engine->phase(), QString("idle"));
        QCOMPARE(mpv->props.value("pause").toBool(), true);
    }

    void aFileThatNeverOpensFailsThenMovesOn() {
        engine->setLoadTimeout(200);
        reserveAndLoad();
        QTRY_COMPARE(engine->phase(), QString("error"));
        QVERIFY(engine->error().contains("could not open"));
        QVERIFY(engine->errorEndsAt() > 0);
        QTRY_COMPARE_WITH_TIMEOUT(engine->phase(), QString("idle"), Engine::ErrorMs + 2000);
    }

    void aPrepareFailureIsShown() {
        engine->setPreparer([](const QVariantMap &, const QJsonObject &) -> Prepared { throw std::runtime_error("No SoundFont"); });
        engine->reserve(song(1));
        QTRY_COMPARE(engine->phase(), QString("error"));
        QCOMPARE(engine->error(), QString("No SoundFont"));
    }

    void eofPlaysTheNextSongAndErrorFails() {
        mpv->autoLoad = true;
        engine->reserve(song(1));
        engine->reserve(song(2));
        QTRY_COMPARE(engine->phase(), QString("playing"));
        QCOMPARE(engine->song().value("id").toInt(), 1);
        QCOMPARE(engine->queue().size(), 1);
        mpv->event({{"event", "end-file"}, {"reason", "stop"}}); // our own stop: nothing
        QTest::qWait(50);
        QCOMPARE(engine->song().value("id").toInt(), 1);
        mpv->event({{"event", "end-file"}, {"reason", "eof"}});
        QTRY_COMPARE(engine->song().value("id").toInt(), 2);
        QTRY_COMPARE(engine->phase(), QString("playing"));
        mpv->event({{"event", "end-file"}, {"reason", "error"}});
        QTRY_COMPARE(engine->phase(), QString("error"));
    }

    void introWaitsAndSpaceSkipsIt() {
        cfg["intro"] = 30;
        mpv->autoLoad = true;
        engine->reserve(song(1));
        QTRY_COMPARE(engine->phase(), QString("intro"));
        QTest::qWait(100);
        QVERIFY(!mpv->names().contains("loadfile"));
        QCOMPARE(engine->introLength(), 30);
        engine->pause();
        QTRY_COMPARE(engine->phase(), QString("playing"));
    }

    void pauseKeyTempoAndLayers() {
        mpv->autoLoad = true;
        engine->reserve(song(1, "midi"));
        QTRY_COMPARE(engine->phase(), QString("playing"));
        engine->pause();
        QCOMPARE(engine->phase(), QString("paused"));
        QTRY_COMPARE(mpv->props.value("pause").toBool(), true);
        engine->pause();
        QCOMPARE(engine->phase(), QString("playing"));
        for (int i = 0; i < 20; ++i)
            engine->changeKey(1);
        QCOMPARE(engine->key(), 12);
        QTRY_VERIFY(mpv->props.value("lavfi-complex").toString().contains("rubberband=pitch=2.00000"));
        engine->resetKey();
        QCOMPARE(engine->key(), 0);
        for (int i = 0; i < 20; ++i)
            engine->changeTempo(-0.05);
        QCOMPARE(engine->tempo(), 0.5);
        QTRY_COMPARE(mpv->props.value("speed").toDouble(), 0.5);
        engine->changeTempo(0.05);
        QCOMPARE(engine->tempo(), 0.55);
        QVERIFY(engine->canMelody());
        QVERIFY(!engine->melody());
        engine->toggleLayer("melody");
        QVERIFY(engine->melody());
        QCOMPARE(cfg.value("melody").toBool(), true); // remembered for the next song
        QVERIFY(saves > 0);
        QTRY_VERIFY(mpv->props.value("lavfi-complex").toString().contains("[aid2]volume=1"));
        engine->setVolume(500);
        QCOMPARE(engine->volume(), 130);
        QTRY_COMPARE(mpv->props.value("volume").toInt(), 130);
        engine->restart();
        QTRY_COMPARE(mpv->last("seek"), QJsonArray({"seek", 0, "absolute"}));
    }

    void layersAreOnlyToggledWhenTheSongHasThem() {
        mpv->autoLoad = true;
        engine->reserve(song(1));
        QTRY_COMPARE(engine->phase(), QString("playing"));
        engine->toggleLayer("chorus");
        QCOMPARE(engine->chorus(), true);
        QCOMPARE(saves, 0);
    }

    void syncReportsWhetherItAppliedAndWritesTheLrc() {
        QVERIFY(!engine->changeSync(0.5)); // no song
        const QString lrc = home->path() + "/song1.lrc";
        writeFile(home->path() + "/song1.mp3", "x");
        writeFile(lrc, "[ar:A]\n[00:10.00]Hello\n");
        mpv->autoLoad = true;
        engine->reserve(song(1));
        QTRY_COMPARE(engine->phase(), QString("playing"));
        QSignalSpy written(engine.get(), &Engine::lyricsWritten);
        QVERIFY(engine->changeSync(0.5));
        QCOMPARE(engine->lyricOffset(), 0.5);
        QCOMPARE(testutil::readFile(lrc), QByteArray("[ar:A]\n[offset:-500]\n[00:10.00]Hello\n"));
        QCOMPARE(written.size(), 1);
        QVERIFY(engine->setSync(99));
        QCOMPARE(engine->lyricOffset(), 60.0);
        QVERIFY(engine->setSync(0));
        QCOMPARE(testutil::readFile(lrc), QByteArray("[ar:A]\n[00:10.00]Hello\n"));
        // Tap to sync: line 1 (starts at 14 s) is being sung now, at about 0 s.
        QVERIFY(engine->syncLine(1));
        QVERIFY(qAbs(engine->lyricOffset() + 14.0) < 0.5);
        QVERIFY(!engine->syncLine(7));
    }

    void syncWithoutAnLrcGoesToTheConfig() {
        mpv->autoLoad = true;
        engine->reserve(song(2, "midi"));
        QTRY_COMPARE(engine->phase(), QString("playing"));
        QVERIFY(engine->changeSync(-1.25));
        const QString path = song(2).value("path").toString();
        QCOMPARE(cfg.value("offsets").toObject().value(path).toDouble(), -1.25);
        QVERIFY(engine->setSync(0));
        QVERIFY(!cfg.value("offsets").toObject().contains(path));
        // The next time the song plays, its offset comes back.
        QVERIFY(engine->changeSync(2));
        engine->next();
        engine->reserve(song(2, "midi"));
        QCOMPARE(engine->lyricOffset(), 2.0);
    }

    void reserveAtPutsASongBackInItsSlot() {
        engine->reserve(song(0)); // on stage
        for (int n : {1, 2, 3})
            engine->reserve(song(n));
        engine->reserve(song(9), false, 1);
        auto ids = [&] {
            QList<int> out;
            for (const QVariant &q : engine->queue())
                out << q.toMap().value("song").toMap().value("id").toInt();
            return out;
        };
        QCOMPARE(ids(), QList<int>({1, 9, 2, 3}));
        engine->reserve(song(8), false, 99);
        QCOMPARE(ids().last(), 8);
        engine->reserve(song(7), true);
        QCOMPARE(ids().first(), 7);
        const int qid = engine->queue()[3].toMap().value("qid").toInt(); // song 2
        engine->moveTop(qid);
        QCOMPARE(ids().first(), 2);
        engine->unqueue(qid);
        QVERIFY(!ids().contains(2));
        const QVariantList before = engine->queue();
        engine->clearQueue();
        QVERIFY(engine->queue().isEmpty());
        engine->restoreQueue(before);
        QCOMPARE(engine->queue(), before);
    }

    void stageAndClock() {
        mpv->autoLoad = true;
        engine->reserve(song(1));
        QTRY_COMPARE(engine->phase(), QString("playing"));
        mpv->event({{"event", "property-change"}, {"name", "time-pos"}, {"data", 13.0}});
        QTRY_VERIFY(engine->clock() >= 13.0);
        QVERIFY(engine->clock() < 14.0);
        const QVariantMap s = engine->stage(13.0);
        QCOMPARE(s.value("now").toInt(), 0);
        QCOMPARE(s.value("page").toInt(), 0);
        QCOMPARE(engine->stage(8.0).value("dots").toInt(), 2);
        engine->pause();
        const double frozen = engine->clock();
        QTest::qWait(60);
        QCOMPARE(engine->clock(), frozen);
    }
};

QTEST_MAIN(EngineTests)
#include "engine_tests.moc"
