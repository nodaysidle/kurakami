// Inbox -> song book, ported from the Python suite (tests/test_pipeline.py:
// Importer) with the same expected values. The lyrics lookup and the track
// length are replaced, so nothing reaches the network; the dummy "x" files
// carry no tags, so ffprobe finds none (as the Python tests' patched tags()).

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QtTest>
#include <stdexcept>

#include "config.h"
#include "importer.h"
#include "library.h"
#include "lrclib.h"
#include "paths.h"
#include "testutil.h"

using testutil::readFile;
using testutil::writeFile;

namespace {

QHash<QString, Importer::Group> byName(const QList<Importer::Group> &groups) {
    QHash<QString, Importer::Group> out;
    for (const auto &g : groups)
        out.insert(g.name, g);
    return out;
}

QStringList names(const QList<Importer::Group> &groups) {
    QStringList out;
    for (const auto &g : groups)
        out << g.name;
    return out;
}

QSet<QString> suffixes(const QStringList &files) {
    QSet<QString> out;
    for (const QString &f : files)
        out.insert(Library::suffix(Library::fileName(f)));
    return out;
}

} // namespace

class ImporterTests : public QObject {
    Q_OBJECT

    std::unique_ptr<testutil::IsolatedHome> home;
    QString tmp, inbox, dest;
    QStringList said;
    std::function<void(const QString &)> say = [this](const QString &m) { said << m; };

    void make(std::initializer_list<const char *> files) {
        for (const char *n : files)
            QVERIFY(writeFile(inbox + "/" + n, "x"));
    }
    void chorus(const QString &dir) {
        writeFile(dir + "/song.ini", "[song]\nname = Chorus Song\nartist = Chart Dude\n");
        writeFile(dir + "/notes.mid", "x");
    }
    QList<Importer::Group> planned(QStringList *skipped = nullptr) {
        QStringList s;
        return Importer::plan(inbox, skipped ? skipped : &s);
    }

private slots:
    void init() {
        home = std::make_unique<testutil::IsolatedHome>();
        tmp = home->path();
        inbox = tmp + "/inbox";
        dest = tmp + "/lib";
        QDir().mkpath(inbox);
        said.clear();
        Importer::setFinder([](const QString &, const QString &, double) { return qMakePair(QString(), QString("no match")); });
        Lrclib::setLength([](const QString &) { return 100.0; }); // no ffprobe on the dummy files
    }
    void cleanup() {
        Importer::setFinder({});
        Lrclib::setLength({});
        home.reset();
    }

    void planGroupsPairsAndKinds() {
        make({"Artist - Song.mp3", "Artist - Song.lrc", "Other - Tune.mp3", "Other - Tune (lyrics).lrc", "Disc - Cdg.mp3",
              "Disc - Cdg.cdg", "junk.mp3", "lonely.lrc"});
        chorus(inbox + "/Chart Dude - Chorus Song");
        QStringList skipped;
        const auto groups = planned(&skipped);
        const auto g = byName(groups);
        QCOMPARE(QSet<QString>(g.keyBegin(), g.keyEnd()),
                 QSet<QString>({"Artist - Song", "Other - Tune", "Disc - Cdg", "Chart Dude - Chorus Song"}));
        QCOMPARE(g["Artist - Song"].kind, QString("song"));
        QVERIFY(g["Artist - Song"].hasLrc);
        QCOMPARE(suffixes(g["Artist - Song"].files), QSet<QString>({".mp3", ".lrc"}));
        QVERIFY(g["Other - Tune"].hasLrc); // 'X (lyrics).lrc' pairs with 'X.mp3'
        QCOMPARE(g["Disc - Cdg"].kind, QString("cdg"));
        QVERIFY(g["Disc - Cdg"].hasLrc); // CDG draws its own lyrics
        QCOMPARE(g["Chart Dude - Chorus Song"].kind, QString("chorus"));
        QVERIFY(g["Chart Dude - Chorus Song"].dir);
        QVERIFY(g["Chart Dude - Chorus Song"].hasLrc);
        QCOMPARE(skipped, QStringList({inbox + "/junk.mp3"})); // no 'Artist - Title'
        QCOMPARE(g["Artist - Song"].files.size(), 2);          // the lone .lrc is dropped
        // chorus folders first, then the files in name order (the Python app's order)
        QCOMPARE(names(groups), QStringList({"Chart Dude - Chorus Song", "Artist - Song", "Disc - Cdg", "Other - Tune"}));
        QCOMPARE(g["Disc - Cdg"].files, QStringList({inbox + "/Disc - Cdg.cdg", inbox + "/Disc - Cdg.mp3"}));
    }

    void planWithoutAnInboxThrows() {
        QStringList skipped;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, Importer::plan(tmp + "/missing", &skipped));
    }

    void importMovesFetchesLyricsButNeverForCdg() {
        make({"Solo - Tune.mp3", "Disc - Cdg.mp3", "Disc - Cdg.cdg", "Done - Song.mp3", "Done - Song.lrc",
              "Dual - Format.mp3", "Dual - Format.mp4"});
        QList<std::tuple<QString, QString, double>> looked;
        Importer::setFinder([&](const QString &artist, const QString &title, double dur) {
            looked.append({artist, title, dur});
            return qMakePair(QString("[ar:X]\n[00:05.00] Hi\n"), QString("X - Y"));
        });
        const auto groups = planned();
        QStringList done = Importer::importGroups(groups, dest, false, true, nullptr, say);
        done.sort();
        QCOMPARE(done, QStringList({"Disc - Cdg", "Done - Song", "Dual - Format", "Solo - Tune"}));
        // once per song, not per format
        QCOMPARE(looked, (QList<std::tuple<QString, QString, double>>{{"Dual", "Format", 100.0}, {"Solo", "Tune", 100.0}}));
        QStringList dual = QDir(dest).entryList({"Dual - Format.*"}, QDir::Files);
        for (QString &f : dual)
            f = Library::suffix(f);
        dual.sort();
        QCOMPARE(dual, QStringList({".lrc", ".mp3", ".mp4"}));
        QVERIFY(QFileInfo::exists(dest + "/Solo - Tune.mp3"));
        QVERIFY(QFileInfo::exists(dest + "/Disc - Cdg.cdg"));
        QVERIFY(QFileInfo::exists(dest + "/Done - Song.lrc"));
        QVERIFY(!QFileInfo::exists(dest + "/Disc - Cdg.lrc"));
        QCOMPARE(readFile(dest + "/Solo - Tune.lrc"), QByteArray("[ar:X]\n[00:05.00] Hi\n"));
        QVERIFY(!QFileInfo::exists(inbox + "/Solo - Tune.mp3")); // moved, not copied
        QVERIFY(said.contains("  Solo - Tune: lyrics saved (X - Y)"));
        QCOMPARE(said.count("  Dual - Format: lyrics saved (X - Y)"), 1);
    }

    void importReportsAMissedLookup() {
        make({"Solo - Tune.mp3"});
        QCOMPARE(Importer::importGroups(planned(), dest, false, true, nullptr, say), QStringList({"Solo - Tune"}));
        QCOMPARE(said, QStringList({"  Solo - Tune: lyrics no match"}));
        QVERIFY(!QFileInfo::exists(dest + "/Solo - Tune.lrc"));
    }

    void importSkipsWhatIsAlreadyThere() {
        make({"Artist - Tune.mp3"});
        QVERIFY(writeFile(dest + "/Artist - Tune.mp3", "old"));
        QCOMPARE(Importer::importGroups(planned(), dest, false, true, nullptr, say), QStringList());
        QCOMPARE(readFile(dest + "/Artist - Tune.mp3"), QByteArray("old")); // never overwritten
        QVERIFY(QFileInfo::exists(inbox + "/Artist - Tune.mp3"));
        QVERIFY(said.contains("skip (already in library): Artist - Tune"));
    }

    void importSkipsTheSameSongUnderAnotherName() {
        {
            Library::Db db;
            QSqlQuery q(db.handle());
            q.prepare("INSERT INTO songs(number,path,root,kind,title,artist,lang,country,nkey,prio)"
                      " VALUES(10000,?,?,'audio',?,?,'','',?,5)");
            for (const QVariant &v : QVariantList{tmp + "/old.mp3", tmp, QString("Come Finirà"), QString("Fabri Fibra"),
                                                  Library::norm("Come Finirà", "Fabri Fibra")})
                q.addBindValue(v);
            QVERIFY(q.exec());
        }
        make({"Fabri Fibra - Come Finirà (Live).mp3"}); // same song, another file name
        QCOMPARE(Importer::importGroups(planned(), dest, false, true, nullptr, say), QStringList());
        QVERIFY(QFileInfo::exists(inbox + "/Fabri Fibra - Come Finirà (Live).mp3"));
        QVERIFY(said.contains("skip (already in library): Fabri Fibra - Come Finirà (Live)"));
    }

    void importCopyKeepsSourceAndWholeFolders() {
        chorus(inbox + "/Chart Dude - Chorus Song");
        writeFile(inbox + "/Chart Dude - Chorus Song/song.ogg", "x");
        make({"Copy - Me.mp3"});
        QCOMPARE(Importer::importGroups(planned(), dest, true, true, nullptr, {}),
                 QStringList({"Chart Dude - Chorus Song", "Copy - Me"}));
        QVERIFY(QFileInfo::exists(inbox + "/Copy - Me.mp3"));
        QVERIFY(QFileInfo::exists(inbox + "/Chart Dude - Chorus Song/song.ogg"));
        QVERIFY(QFileInfo::exists(dest + "/Copy - Me.mp3"));
        QVERIFY(QFileInfo::exists(dest + "/Chart Dude - Chorus Song/song.ogg"));
        QCOMPARE(QFileInfo(dest + "/Copy - Me.mp3").lastModified(), QFileInfo(inbox + "/Copy - Me.mp3").lastModified());
    }

    void importMovesWholeFolders() {
        chorus(inbox + "/Chart Dude - Chorus Song");
        QCOMPARE(Importer::importGroups(planned(), dest, false, true, nullptr, say), QStringList({"Chart Dude - Chorus Song"}));
        QVERIFY(!QFileInfo::exists(inbox + "/Chart Dude - Chorus Song"));
        QVERIFY(QFileInfo::exists(dest + "/Chart Dude - Chorus Song/notes.mid"));
        // a second chart of the same name stays in the inbox
        chorus(inbox + "/Chart Dude - Chorus Song");
        QCOMPARE(Importer::importGroups(planned(), dest, false, true, nullptr, say), QStringList());
        QVERIFY(said.contains("skip (already in library): Chart Dude - Chorus Song"));
    }

    void noLyricsFlag() {
        make({"Solo - Tune.mp3"});
        Importer::setFinder([](const QString &, const QString &, double) -> QPair<QString, QString> {
            qFatal("lookup should be skipped");
        });
        QCOMPARE(Importer::importGroups(planned(), dest, false, false, nullptr, {}), QStringList({"Solo - Tune"}));
        QVERIFY(!QFileInfo::exists(dest + "/Solo - Tune.lrc"));
    }

    void ensureFolderAndDefaultDest() {
        QJsonObject cfg{{"folders", QJsonArray()}};
        QVERIFY(Importer::ensureFolder(cfg, dest, "tl", "PH"));
        QCOMPARE(cfg.value("folders").toArray(),
                 QJsonArray({QJsonObject{{"path", dest}, {"start", 10000}, {"lang", "tl"}, {"country", "PH"}}}));
        const QJsonObject saved = QJsonDocument::fromJson(readFile(Paths::configFile())).object();
        QCOMPARE(saved.value("folders").toArray().first().toObject().value("path").toString(), dest);
        QVERIFY(!Importer::ensureFolder(cfg, dest));          // same folder
        QVERIFY(!Importer::ensureFolder(cfg, dest + "/sub")); // covered by a parent
        QVERIFY(!Importer::ensureFolder(cfg, dest + "/"));
        QVERIFY(Importer::ensureFolder(cfg, dest + "-other")); // a sibling with a longer name is not inside it
        cfg = QJsonObject{{"folders", QJsonArray{QJsonObject{{"path", tmp + "/a"}, {"start", 20000}, {"lang", ""}, {"country", ""}}}}};
        QVERIFY(Importer::ensureFolder(cfg, dest));
        QCOMPARE(cfg.value("folders").toArray().last().toObject().value("start").toInteger(), 30000);
        cfg = QJsonObject{{"folders", QJsonArray{QJsonObject{{"path", ""}, {"start", 10000}}}}};
        QVERIFY(Importer::ensureFolder(cfg, dest)); // a blank folder entry covers nothing
        QCOMPARE(cfg.value("folders").toArray().last().toObject().value("start").toInteger(), 20000);
        QCOMPARE(Importer::defaultDest(QJsonObject{{"folders", QJsonArray{QJsonObject{{"path", "~/Music/K"}}}}}),
                 QDir::homePath() + "/Music/K");
        QCOMPARE(Importer::defaultDest({}), QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/Karaoke");
    }

    void namesComeFromTagsWhenTheFileNameHasNone() {
        const QString song = inbox + "/track01.mp3";
        QProcess ff;
        ff.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "sine=f=440:d=1", "-metadata", "artist=Tag Singer",
                            "-metadata", "title=TAG SONG", song});
        QVERIFY(ff.waitForFinished(60000) && ff.exitCode() == 0);
        QCOMPARE(Importer::tags(song), qMakePair(QString("Tag Singer"), QString("TAG SONG")));
        QCOMPARE(Importer::targetName("track01", song), QString("Tag Singer - Tag Song"));
        QCOMPARE(Importer::targetName("Named - Already", song), QString("Named - Already"));
        QCOMPARE(names(planned()), QStringList({"Tag Singer - Tag Song"}));
        const auto none = Importer::tags(tmp + "/missing.mp3");
        QVERIFY(none.first.isNull() && none.second.isNull());
    }
};

QTEST_MAIN(ImporterTests)
#include "importer_tests.moc"
