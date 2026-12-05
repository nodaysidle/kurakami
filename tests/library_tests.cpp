// The song book, names, lyrics files, config and log. Names and a whole scan
// are checked against what the Python Kuraoke Kami made of the same input
// (tests/data/library/golden.json): a different title, key or order here
// would renumber the user's songs.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>
#include <QtTest>
#include <sys/stat.h>
#include <utime.h>

#include "config.h"
#include "library.h"
#include "log.h"
#include "paths.h"
#include "testutil.h"

using testutil::writeFile;

namespace {

QJsonObject golden() {
    static const QJsonObject g =
        QJsonDocument::fromJson(testutil::readFile(TEST_DATA "/library/golden.json")).object();
    return g;
}

QString name(const QVariant &path) { return path.toString().section('/', -1); }

QHash<QString, QVariantMap> byName(const QVariantList &rows) {
    QHash<QString, QVariantMap> out;
    for (const QVariant &r : rows)
        out.insert(name(r.toMap().value("path")), r.toMap());
    return out;
}

Library::Query all() {
    Library::Query q;
    q.limit = 100;
    return q;
}

double statMtime(const QString &path) {
    struct stat st;
    ::stat(QFile::encodeName(path).constData(), &st);
    return double(st.st_mtim.tv_sec) + double(st.st_mtim.tv_nsec) * 1e-9;
}

} // namespace

class LibraryTests : public QObject {
    Q_OBJECT

    std::unique_ptr<testutil::IsolatedHome> home;
    QString a, b;
    QJsonObject cfg;

private slots:
    // The Python Library fixture: two folders, every kind, things to skip.
    void init() {
        home = std::make_unique<testutil::IsolatedHome>();
        a = home->path() + "/a";
        b = home->path() + "/b";
        for (const char *f : {"Abba - Waterloo.mp3", "Abba - Waterloo.mp4", "Abba - Waterloo.mid", "Zed - Song.mp3",
                              "Zed - Song.cdg", "Solo.mp3", "orphan.cdg", "notes.txt"})
            writeFile(a + "/" + f, "x");
        writeFile(b + "/Rico - Ang Kanta.mid", "x");
        writeFile(a + "/pack/Band - Chart/song.ini", "[song]\nname = Chart Name\nartist = Chart Band\n");
        writeFile(a + "/pack/Band - Chart/song.ogg", "x");
        cfg = QJsonObject{{"folders", QJsonArray{
            QJsonObject{{"path", a}, {"start", 1000}, {"lang", "en"}, {"country", "US"}},
            QJsonObject{{"path", b}, {"start", 50000}, {"lang", "tl"}, {"country", "PH"}}}}};
    }
    void cleanup() { home.reset(); }

    void namesMatchPython() {
        for (const QJsonValue &v : golden().value("names").toArray()) {
            const QJsonObject c = v.toObject();
            if (c.contains("in")) {
                const QString in = c.value("in").toString();
                QCOMPARE(Library::cleanStem(in), c.value("clean").toString());
                const auto [t, ar] = Library::splitName(in);
                QCOMPARE(QJsonArray({t, ar}), c.value("split").toArray());
                QCOMPARE(Library::norm(t, ar), c.value("norm").toString());
            } else {
                QCOMPARE(Library::norm(c.value("title").toString(), c.value("artist").toString()), c.value("norm").toString());
            }
        }
    }

    void scanMatchesPython() {
        const QJsonObject s = golden().value("scan").toObject();
        const QString root = home->path() + "/g";
        const QJsonObject lrcs = s.value("lrcs").toObject();
        for (const QJsonValue &f : s.value("files").toArray())
            QVERIFY(writeFile(root + "/" + f.toString(), lrcs.value(f.toString()).toString("x").toUtf8()));
        for (const QJsonValue &c : s.value("chorus").toArray()) {
            const QJsonObject files = c.toArray()[1].toObject();
            for (auto it = files.begin(); it != files.end(); ++it)
                writeFile(root + "/" + c.toArray()[0].toString() + "/" + it.key(), it.value().toString().toUtf8());
        }
        const QJsonObject gcfg{{"folders", QJsonArray{
            QJsonObject{{"path", root + "/a"}, {"start", 1000}, {"lang", "en"}, {"country", "US"}},
            QJsonObject{{"path", root + "/b/"}, {"start", 50000}, {"lang", "tl"}, {"country", "PH"}}}}};
        QString error;
        QCOMPARE(Library::scan(gcfg, false, {}, {}, &error), s.value("count").toInt());
        Library::Query q = all();
        q.byNumber = true;
        q.limit = 1000;
        const QVariantList rows = Library::query(q).first;
        const QJsonArray want = s.value("rows").toArray();
        QCOMPARE(rows.size(), want.size());
        for (int i = 0; i < rows.size(); ++i) {
            const QVariantMap r = rows[i].toMap();
            const QJsonObject w = want[i].toObject();
            for (auto it = w.begin(); it != w.end(); ++it) {
                QVariant v = r.value(it.key());
                if (v.typeId() == QMetaType::QString)
                    v = v.toString().replace(root, "@");
                QVERIFY2(QJsonValue::fromVariant(v) == it.value(),
                         qPrintable(QString("row %1 %2: %3, want %4").arg(i).arg(it.key(), v.toString(), it.value().toVariant().toString())));
            }
        }
    }

    void scanAndNumbers() {
        QCOMPARE(Library::scan(cfg), 7);
        auto rows = byName(Library::query(all()).first);
        QCOMPARE(rows.value("Zed - Song.cdg").value("kind").toString(), QString("cdg"));
        QVERIFY(!rows.contains("Zed - Song.mp3"));
        QVERIFY(!rows.contains("orphan.cdg"));
        QCOMPARE(rows.value("Band - Chart").value("kind").toString(), QString("chorus"));
        QHash<QString, qint64> nums;
        for (const auto &r : rows)
            nums.insert(r.value("path").toString(), r.value("number").toLongLong());
        qint64 top = 0;
        for (auto it = nums.begin(); it != nums.end(); ++it)
            if (!it.key().contains("Rico")) {
                QVERIFY(it.value() >= 1000 && it.value() < 1100);
                top = qMax(top, it.value());
            }
        QCOMPARE(Library::byNumber(50000).value("title").toString(), QString("Ang Kanta"));
        writeFile(a + "/New - Late.mp3", "x"); // rescan keeps numbers, a new song gets the next one
        Library::scan(cfg);
        QHash<QString, qint64> again;
        for (const QVariant &r : Library::query(all()).first)
            again.insert(r.toMap().value("path").toString(), r.toMap().value("number").toLongLong());
        for (auto it = nums.begin(); it != nums.end(); ++it)
            QCOMPARE(again.value(it.key()), it.value());
        QCOMPARE(again.value(a + "/New - Late.mp3"), top + 1);
        QFile::remove(a + "/Solo.mp3"); // vanished files leave the book
        Library::scan(cfg);
        QVERIFY(!byName(Library::query(all()).first).contains("Solo.mp3"));
    }

    void searchFilterDedupe() {
        Library::scan(cfg);
        Library::Query q;
        q.text = "water";
        QCOMPARE(Library::query(q).first.size(), 3);
        QCOMPARE(Library::query(q).first.first().toMap().value("title").toString(), QString("Waterloo"));
        q.dedupe = true;
        const QVariantList d = Library::query(q).first;
        QCOMPARE(d.size(), 1);
        QCOMPARE(d.first().toMap().value("kind").toString(), QString("video")); // best format wins
        Library::Query n;
        n.text = "50000";
        QCOMPARE(Library::query(n).first.first().toMap().value("title").toString(), QString("Ang Kanta"));
        Library::Query l = all();
        l.langs = {"tl"};
        for (const QVariant &r : Library::query(l).first)
            QCOMPARE(r.toMap().value("lang").toString(), QString("tl"));
        Library::Query c = all();
        c.countries = {"US"};
        QCOMPARE(Library::query(c).first.size(), 6);
    }

    void numberOrderAndStart() {
        Library::scan(cfg);
        Library::Query q = all();
        q.byNumber = true;
        QList<qint64> nums;
        for (const QVariant &r : Library::query(q).first)
            nums.append(r.toMap().value("number").toLongLong());
        QList<qint64> sorted = nums;
        std::sort(sorted.begin(), sorted.end());
        QCOMPARE(nums, sorted);
        q.fromNumber = 50000;
        auto [rows, more] = Library::query(q);
        QCOMPARE(rows.size(), 1);
        QVERIFY(!more);
        q.fromNumber = nums[1];
        q.limit = 2;
        auto [page, more2] = Library::query(q);
        QCOMPARE(page.size(), 2);
        QCOMPARE(page[0].toMap().value("number").toLongLong(), nums[1]);
        QCOMPARE(page[1].toMap().value("number").toLongLong(), nums[2]);
        QVERIFY(more2);
    }

    void rebuildRenumbers() {
        Library::scan(cfg);
        QJsonArray folders = cfg.value("folders").toArray();
        QJsonObject first = folders[0].toObject();
        first["start"] = 7000;
        folders[0] = first;
        cfg["folders"] = folders;
        Library::scan(cfg, true);
        Library::Query q = all();
        q.langs = {"en"};
        for (const QVariant &r : Library::query(q).first) {
            const qint64 n = r.toMap().value("number").toLongLong();
            QVERIFY(n >= 7000 && n < 7100);
        }
    }

    void lyricsColumns() {
        writeFile(a + "/Abba - Waterloo.lrc", "[00:01.00]Water\n");
        QCOMPARE(Library::scan(cfg), 7);
        const auto rows = byName(Library::query(all()).first);
        auto lyrics = [&](const char *n) { return rows.value(n).value("lyrics").toString(); };
        QCOMPARE(lyrics("Abba - Waterloo.mp3"), QString("line"));
        QCOMPARE(lyrics("Abba - Waterloo.mp4"), QString("line")); // same stem: one .lrc for both
        QCOMPARE(lyrics("Abba - Waterloo.mid"), QString("embedded"));
        QCOMPARE(lyrics("Zed - Song.cdg"), QString("cdg"));
        QCOMPARE(lyrics("Solo.mp3"), QString("none"));
        QCOMPARE(lyrics("Band - Chart"), QString("none"));
        QCOMPARE(lyrics("Rico - Ang Kanta.mid"), QString("embedded"));
        const QVariantMap mp3 = rows.value("Abba - Waterloo.mp3");
        QCOMPARE(mp3.value("size").toLongLong(), 1);
        QCOMPARE(mp3.value("mtime").toDouble(), statMtime(mp3.value("path").toString()));
    }

    void missingFilterAndFacets() {
        writeFile(a + "/Abba - Waterloo.lrc", "[00:01.00]Water\n");
        writeFile(a + "/Solo.lrc", "[kk:suspect]\n[00:01.00]Hi\n");
        Library::scan(cfg);
        Library::Query q = all();
        q.missing = true;
        auto [rows, more] = Library::query(q);
        QVERIFY(!more);
        QCOMPARE(QSet<QString>({name(rows[0].toMap().value("path")), name(rows[1].toMap().value("path"))}),
                 QSet<QString>({"Solo.mp3", "Band - Chart"}));
        const QVariantMap f = Library::facets();
        QCOMPARE(f.value("total").toInt(), 7);
        QCOMPARE(f.value("missing").toInt(), 2);
        QCOMPARE(f.value("lang").toStringList(), QStringList({"en", "tl"}));
        QCOMPARE(Library::query(all()).first.size(), 7);
    }

    void refreshAfterLrcWrite() {
        Library::scan(cfg);
        Library::Query q;
        q.text = "solo";
        QCOMPARE(Library::query(q).first.first().toMap().value("lyrics").toString(), QString("none"));
        writeFile(a + "/Solo.lrc", "[00:01.00]Hi\n");
        QCOMPARE(Library::refresh(a + "/Solo.mp3"), QString("line"));
        QCOMPARE(Library::query(q).first.first().toMap().value("lyrics").toString(), QString("line"));
        QVERIFY(Library::refresh(a + "/not in book.mp3").isEmpty());
    }

    void renameKeepsNumber() {
        Library::scan(cfg);
        const auto before = byName(Library::query(all()).first);
        QVERIFY(QFile::rename(a + "/Solo.mp3", a + "/Solo Renamed.mp3")); // same size and mtime: same song
        QList<QPair<QString, QString>> moved;
        QCOMPARE(Library::scan(cfg, false, {}, [&](const QString &o, const QString &n) { moved.append({o, n}); }), 7);
        QCOMPARE(moved, (QList<QPair<QString, QString>>{{a + "/Solo.mp3", a + "/Solo Renamed.mp3"}}));
        const auto after = byName(Library::query(all()).first);
        QVERIFY(!after.contains("Solo.mp3"));
        QCOMPARE(after.value("Solo Renamed.mp3").value("number"), before.value("Solo.mp3").value("number"));
        QCOMPARE(after.value("Solo Renamed.mp3").value("id"), before.value("Solo.mp3").value("id"));
    }

    void renameKeepsNumberByName() {
        Library::scan(cfg);
        const auto before = byName(Library::query(all()).first);
        QVERIFY(QFile::rename(a + "/Solo.mp3", a + "/Solo (2).mp3"));
        struct utimbuf later{time(nullptr) + 60, time(nullptr) + 60};
        utime(QFile::encodeName(a + "/Solo (2).mp3").constData(), &later); // size/mtime no longer match
        Library::scan(cfg);
        QCOMPARE(byName(Library::query(all()).first).value("Solo (2).mp3").value("number"),
                 before.value("Solo.mp3").value("number"));
    }

    void lrcForAndTarget() {
        const QString song = home->path() + "/Band - Song.mp3";
        writeFile(song, "x");
        QVERIFY(Library::lrcFor(song).isEmpty());
        QCOMPARE(Library::lrcTarget(song), home->path() + "/Band - Song.lrc");
        writeFile(home->path() + "/BAND - SONG.LRC", "[00:01.00]Hi\n");
        QCOMPARE(Library::lrcFor(song), home->path() + "/BAND - SONG.LRC"); // case-insensitive stem
        QCOMPARE(Library::lrcTarget(home->path() + "/x.tar.gz"), home->path() + "/x.tar.lrc");
    }

    void statusAudioAndChorus() {
        const QString song = home->path() + "/Band - Song.mp3", lrc = home->path() + "/Band - Song.lrc";
        writeFile(song, "x");
        QCOMPARE(Library::lyricsStatus(song, "audio"), QString("none"));
        writeFile(lrc, "[00:01.00]Hi\n");
        QCOMPARE(Library::lyricsStatus(song, "audio"), QString("line"));
        writeFile(lrc, "[00:01.00]<00:01.00>Hi\n");
        QCOMPARE(Library::lyricsStatus(song, "audio"), QString("word"));
        writeFile(lrc, "[kk:suspect]\n[00:01.00]Hi\n");
        QCOMPARE(Library::lyricsStatus(song, "audio"), QString("suspect"));
        QCOMPARE(Library::lyricsStatus(song, "midi"), QString("embedded"));
        QCOMPARE(Library::lyricsStatus(song, "cdg"), QString("cdg"));
        const QString d = home->path() + "/pack/Band - Chart";
        writeFile(d + "/song.ini", "[song]\n");
        QVERIFY(Library::lrcFor(d).isEmpty());
        QCOMPARE(Library::lyricsStatus(d, "chorus"), QString("none"));
        writeFile(d + "/notes.chart", "[Song]\n{\n}\n");
        QCOMPARE(Library::lyricsStatus(d, "chorus"), QString("embedded"));
    }

    void writeLrcIsAtomicUtf8() {
        const QString f = home->path() + "/x.lrc";
        QVERIFY(Library::writeLrc(f, "[00:01.00]Ça\r\n"));
        QCOMPARE(testutil::readFile(f), QByteArray("[00:01.00]\xc3\x87" "a\r\n"));
    }

    void oldBookOpensAndKeepsNumbers() {
        const QString songs = home->path() + "/songs", song = songs + "/Band - Song.mp3";
        writeFile(song, "x");
        QDir().mkpath(Paths::dataDir());
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "old");
            db.setDatabaseName(Paths::dbFile());
            QVERIFY(db.open());
            QSqlQuery q(db); // the pre-lyrics schema
            QVERIFY(q.exec("CREATE TABLE songs(id INTEGER PRIMARY KEY, number INTEGER UNIQUE, path TEXT UNIQUE,"
                           " root TEXT, kind TEXT, title TEXT, artist TEXT, lang TEXT, country TEXT, nkey TEXT, prio INT)"));
            q.prepare("INSERT INTO songs(number,path,root,kind,title,artist,lang,country,nkey,prio) VALUES(77,?,?,'audio','Song','Band','en','','bandsong',5)");
            q.addBindValue(song);
            q.addBindValue(songs);
            QVERIFY(q.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase("old");
        QCOMPARE(Library::scan(QJsonObject{{"folders", QJsonArray{QJsonObject{{"path", songs}, {"start", 10}}}}}), 1);
        const QVariantMap row = Library::byNumber(77);
        QCOMPARE(row.value("lyrics").toString(), QString("none"));
        QCOMPARE(row.value("size").toInt(), 1);
    }

    void configCoerce() {
        QCOMPARE(Config::coerce("intro", 8)->toInt(), 8);
        QCOMPARE(Config::coerce("intro", 2.5)->toDouble(), 2.5);
        QCOMPARE(Config::coerce("port", 8891.0)->toInt(), 8891);
        QCOMPARE(Config::coerce("dedupe", true)->toBool(), true);
        QCOMPARE(*Config::coerce("lang_filter", QJsonArray{"en", "tl"}), QJsonValue(QJsonArray{"en", "tl"}));
        QVERIFY(Config::coerce("folders", QJsonArray{QJsonObject{{"path", "/x"}}}));
        const QList<QPair<QString, QJsonValue>> bad{
            {"intro", "5"}, {"intro", true}, {"intro", -1}, {"port", "8890"}, {"port", 0}, {"port", 80.5},
            {"volume", 500}, {"dedupe", 1}, {"lang", 3}, {"lang", "de"}, {"lang_filter", "en"},
            {"lang_filter", QJsonArray{1}}, {"folders", QJsonArray{"/x"}}, {"nope", 1}};
        for (const auto &[key, value] : bad) {
            QString error;
            QVERIFY2(!Config::coerce(key, value, &error), qPrintable(key));
            QVERIFY(error.startsWith(key + ": invalid value"));
        }
    }

    void configLoadAndSave() {
        QCOMPARE(Config::load(), Config::defaults()); // no file
        writeFile(Paths::configFile(), R"({"intro": "soon", "port": 9000, "volume": 70, "token": "abc", "old": 1})");
        QJsonObject c = Config::load();
        QCOMPARE(c.value("intro").toInt(), 5);
        QCOMPARE(c.value("port").toInt(), 9000);
        QCOMPARE(c.value("token").toString(), QString("abc")); // the Python app's token survives
        QVERIFY(!c.contains("old"));
        writeFile(Paths::configFile(), "[1, 2]");
        QCOMPARE(Config::load().value("intro").toInt(), 5);
        c["lang"] = "tl";
        QVERIFY(Config::save(c));
        QCOMPARE(Config::load().value("lang").toString(), QString("tl"));
        QCOMPARE(QFile::permissions(Paths::configFile()) & 0x0077, QFileDevice::Permissions());
    }

    void logTailKeepsErrorsWithTracebacks() {
        writeFile(Paths::logFile(), "2026-11-01 19:00:00,1 INFO started\n2026-11-01 19:00:01,1 ERROR boom\n"
                                    "Traceback (most recent call last):\n  File x\nValueError: no\n2026-11-01 19:00:02,1 INFO fine\n");
        QCOMPARE(Log::tail(10, true), QStringList({"2026-11-01 19:00:01,1 ERROR boom", "Traceback (most recent call last):",
                                                   "  File x", "ValueError: no"}));
        QCOMPARE(Log::tail(2).size(), 2);
        Log::setup();
        qCritical("disk on fire");
        QVERIFY(Log::tail(1, true).first().endsWith(" ERROR disk on fire"));
    }
};

QTEST_MAIN(LibraryTests)
#include "library_tests.moc"
