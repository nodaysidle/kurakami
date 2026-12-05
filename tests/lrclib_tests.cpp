// lrclib.net matching and the HTTP layer, ported from the Python suite
// (tests/test_pipeline.py: LrclibCandidates, LrclibHttp, LrclibLrc) with the
// same expected values. Nothing here reaches the network: the HTTP tests talk
// to a QTcpServer on 127.0.0.1.

#include <QJsonArray>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QtTest>
#include <cmath>

#include "lrclib.h"
#include "lyrics.h"

namespace {

const QJsonObject Synced{{"id", 1}, {"trackName", "Stupido"}, {"artistName", "Marracash"}, {"albumName", "Persona"},
                         {"duration", 288}, {"syncedLyrics", "[00:12.00] Prima riga\n[00:20.50] Seconda\n"},
                         {"plainLyrics", "Prima riga\nSeconda\n"}};
const QJsonObject Plain{{"id", 2}, {"trackName", "Stupido"}, {"artistName", "Marracash"}, {"duration", 290},
                        {"syncedLyrics", QJsonValue::Null}, {"plainLyrics", "Prima riga\nSeconda\n"}};
const QJsonObject Far{{"id", 3}, {"trackName", "Stupido (live)"}, {"artistName", "Marracash"}, {"duration", 400},
                      {"plainLyrics", "x\n"}};

// Python's dict(base, **changes).
QJsonObject with(QJsonObject base, const QJsonObject &changes) {
    for (auto it = changes.begin(); it != changes.end(); ++it)
        base.insert(it.key(), it.value());
    return base;
}

QJsonObject candidate(const QJsonObject &changes = {}) {
    return with({{"id", 7}, {"artist", "Marracash"}, {"title", "Stupido"}, {"album", "Persona"}, {"duration", 100},
                 {"delta", 0}, {"synced", false}, {"lyrics", "One\n\nTwo\nThree\n"}, {"preview", QJsonArray()}},
                changes);
}

using Items = QList<QPair<QString, QString>>;
Items items(const QUrlQuery &q) { return q.queryItems(QUrl::FullyDecoded); }

// One record for the exact /get, the list for every search (the Python tests' lambda).
Lrclib::Getter serving(const QJsonArray &records) {
    return [records](const QString &path, const QUrlQuery &, QString *) -> QJsonValue {
        if (path == "get")
            return records.isEmpty() ? QJsonValue(QJsonValue::Null) : records.first();
        return records;
    };
}

QList<int> ids(const QList<QJsonObject> &cands) {
    QList<int> out;
    for (const QJsonObject &c : cands)
        out << c.value("id").toInt();
    return out;
}

// Text of each parsed line, and its first start rounded (Python's round()).
QStringList lineTexts(const Lyrics::Lines &lines) {
    QStringList out;
    for (const Lyrics::Line &l : lines)
        out << Lyrics::lineText(l).trimmed();
    return out;
}
QList<int> lineStarts(const Lyrics::Lines &lines) {
    QList<int> out;
    for (const Lyrics::Line &l : lines)
        out << int(std::nearbyint(l.first().start));
    return out;
}

// Answers each connection with the next canned reply (the last one repeats)
// and keeps each request's head.
class FakeLrclib : public QObject {
public:
    struct Reply {
        Reply(int s, const QByteArray &b, const QByteArray &h = {}) : status(s), body(b), extraHeaders(h) {}
        int status;
        QByteArray body;
        QByteArray extraHeaders;
    };
    explicit FakeLrclib(QList<Reply> replies) : m_replies(std::move(replies)) {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [this, s] { serve(s); });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
        m_server.listen(QHostAddress::LocalHost, 0);
    }
    QString base() const { return QString("http://127.0.0.1:%1/api/").arg(m_server.serverPort()); }
    QList<QByteArray> requests;

private:
    void serve(QTcpSocket *s) {
        QByteArray &buf = m_buffers[s];
        buf += s->readAll();
        if (!buf.contains("\r\n\r\n"))
            return;
        requests << buf;
        m_buffers.remove(s);
        const Reply r = m_replies.at(std::min(int(requests.size()), int(m_replies.size())) - 1);
        s->write("HTTP/1.1 " + QByteArray::number(r.status) + " X\r\n" + r.extraHeaders
                 + "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(r.body.size())
                 + "\r\nConnection: close\r\n\r\n" + r.body);
        s->flush();
        s->disconnectFromHost();
    }
    QTcpServer m_server;
    QList<Reply> m_replies;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

} // namespace

class LrclibTests : public QObject {
    Q_OBJECT

    QList<int> sleeps;

private slots:
    void init() {
        sleeps.clear();
        Lrclib::setSleeper([this](int s) { sleeps << s; });
        Lrclib::setGetter([](const QString &, const QUrlQuery &, QString *) -> QJsonValue {
            qFatal("unexpected lrclib request");
        });
    }
    void cleanup() {
        Lrclib::setGetter({});
        Lrclib::setBaseUrl({});
        Lrclib::setSleeper({});
        Lrclib::setLength({});
    }

    // ------------------------------------------------------------ candidates

    void rankDedupeAndQueryOrder() {
        QList<QPair<QString, Items>> calls;
        Lrclib::setGetter([&](const QString &path, const QUrlQuery &q, QString *) -> QJsonValue {
            calls.append({path, items(q)});
            if (path == "get")
                return Synced;
            if (q.hasQueryItem("artist_name"))
                return QJsonArray{Synced, Plain, Far};
            if (q.hasQueryItem("q"))
                return QJsonArray();
            return QJsonArray{Plain};
        });
        QString err = "x";
        const auto cands = Lrclib::candidates("Marracash", "Stupido", 288, &err);
        QVERIFY(err.isEmpty());
        QCOMPARE(ids(cands), QList<int>({1, 2})); // synced first, the 400 s cut dropped
        QVERIFY(cands[0].value("synced").toBool());
        QVERIFY(!cands[1].value("synced").toBool());
        QCOMPARE(cands[1].value("lyrics").toString(), Plain.value("plainLyrics").toString());
        QCOMPARE(cands[0].value("preview").toArray(), QJsonArray({"Prima riga", "Seconda"}));
        QCOMPARE(cands[0].value("delta").toDouble(), 0.0);
        QCOMPARE(cands[1].value("delta").toDouble(), 2.0);
        QStringList paths;
        for (const auto &c : calls)
            paths << c.first;
        QCOMPARE(paths, QStringList({"get", "search", "search", "search"}));
        QCOMPARE(calls[0].second, Items({{"artist_name", "Marracash"}, {"track_name", "Stupido"}, {"duration", "288"}}));
        QCOMPARE(calls[1].second, Items({{"artist_name", "Marracash"}, {"track_name", "Stupido"}}));
        QCOMPARE(calls[2].second, Items({{"q", "Marracash Stupido"}}));
        QCOMPARE(calls[3].second, Items({{"track_name", "Stupido"}})); // catches artist typos
    }

    void syncedWinsEvenWhenAPlainMatchIsCloser() {
        const QJsonObject synced = with(Synced, {{"duration", 296}}); // 8 s off
        const QJsonObject plain = with(Plain, {{"duration", 288}});   // exact
        Lrclib::setGetter([&](const QString &path, const QUrlQuery &, QString *) -> QJsonValue {
            return path == "get" ? QJsonValue(synced) : QJsonValue(QJsonArray{plain});
        });
        QString err;
        const auto cands = Lrclib::candidates("Marracash", "Stupido", 288, &err);
        QCOMPARE(ids(cands), QList<int>({1, 2}));
        QVERIFY(cands[0].value("synced").toBool());
        QVERIFY(!cands[1].value("synced").toBool());
    }

    void unknownLengthKeepsEverything() {
        QStringList paths;
        Lrclib::setGetter([&](const QString &path, const QUrlQuery &, QString *) -> QJsonValue {
            paths << path;
            return QJsonArray{with(Synced, {{"duration", 1000}})};
        });
        QString err;
        const auto cands = Lrclib::candidates("A", "B", 0, &err);
        QVERIFY(err.isEmpty());
        QCOMPARE(paths.first(), QString("search")); // no exact call without a length
        QCOMPARE(cands[0].value("delta").toDouble(), 0.0);
    }

    void noTitleAndErrors() {
        QString err;
        QVERIFY(Lrclib::candidates("", "", 100, &err).isEmpty()); // the init() getter fails on any request
        QVERIFY(err.isEmpty());
        Lrclib::setGetter([](const QString &, const QUrlQuery &, QString *e) -> QJsonValue {
            *e = "service unavailable";
            return QJsonValue::Null;
        });
        QVERIFY(Lrclib::candidates("A", "B", 100, &err).isEmpty());
        QCOMPARE(err, QString("service unavailable"));
        Lrclib::setGetter([](const QString &path, const QUrlQuery &, QString *) -> QJsonValue {
            return path == "get" ? QJsonValue(QJsonValue::Null) : QJsonValue(QJsonArray());
        });
        QVERIFY(Lrclib::candidates("A", "B", 100, &err).isEmpty());
        QVERIFY(err.isEmpty());
    }

    void instrumentalRecordsAreDropped() {
        const QJsonObject rec{{"id", 9}, {"trackName", "Song"}, {"artistName", "X"}, {"duration", 100},
                              {"plainLyrics", QJsonValue::Null}, {"syncedLyrics", QJsonValue::Null}};
        Lrclib::setGetter(serving({rec}));
        QString err;
        QVERIFY(Lrclib::candidates("X", "Song", 100, &err).isEmpty());
        QVERIFY(err.isEmpty());
    }

    void titleJunkIsCleanedBeforeSearching() {
        QStringList titles;
        Lrclib::setGetter([&](const QString &, const QUrlQuery &q, QString *) -> QJsonValue {
            titles << q.queryItemValue("track_name", QUrl::FullyDecoded);
            return QJsonValue::Null;
        });
        QString err;
        Lrclib::candidates("", "Stupido (Live) Official Video", 0, &err);
        QCOMPARE(titles, QStringList({"Stupido"}));
    }

    // ------------------------------------------------------------ HTTP

    void notFoundIsNoHitAndNotRetried() {
        FakeLrclib server({{404, "nope"}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QString err = "x";
        QVERIFY(Lrclib::get("get", QUrlQuery("x=1"), &err).isNull());
        QVERIFY(err.isEmpty());
        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(sleeps, QList<int>());
    }

    void badRequestIsNotRetried() {
        FakeLrclib server({{400, "bad"}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QString err;
        QVERIFY(Lrclib::get("get", QUrlQuery("x=1"), &err).isNull());
        QCOMPARE(err, QString("HTTP 400"));
        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(sleeps, QList<int>());
    }

    void serverErrorsRetryAndHonourRetryAfter() {
        const FakeLrclib::Reply busy{503, "busy", "Retry-After: 7\r\n"};
        FakeLrclib server({busy, busy, {200, R"({"id": 9})"}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QString err;
        QCOMPARE(Lrclib::get("search", QUrlQuery("q=x"), &err), QJsonValue(QJsonObject{{"id", 9}}));
        QVERIFY(err.isEmpty());
        QCOMPARE(sleeps, QList<int>({7, 7}));
        QCOMPARE(server.requests.size(), 3);
        QVERIFY(server.requests[0].startsWith("GET /api/search?q=x HTTP/1.1\r\n"));
        QVERIFY(server.requests[0].contains("\r\nUser-Agent: " + Lrclib::userAgent().toUtf8() + "\r\n"));
        QVERIFY(Lrclib::userAgent().startsWith("kurakami/"));
        QVERIFY(Lrclib::userAgent().endsWith(" (https://github.com/nodaysidle/kurakami)"));
    }

    void tooManyRequestsRetriesWithTheBackoff() {
        FakeLrclib server({{429, ""}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QString err;
        QVERIFY(Lrclib::get("search", QUrlQuery("q=x"), &err).isNull());
        QCOMPARE(err, QString("service unavailable"));
        QCOMPARE(server.requests.size(), 3);
        QCOMPARE(sleeps, QList<int>({2, 4}));
    }

    void connectionErrorsRetryThenGiveUp() {
        QTcpServer closed; // a port that was free a moment ago: connections are refused
        QVERIFY(closed.listen(QHostAddress::LocalHost, 0));
        const quint16 port = closed.serverPort();
        closed.close();
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(QString("http://127.0.0.1:%1/api/").arg(port));
        QString err;
        QVERIFY(Lrclib::get("search", QUrlQuery("q=x"), &err).isNull());
        QCOMPARE(err, QString("service unavailable"));
        QCOMPARE(sleeps, QList<int>({2, 4}));
    }

    void badJsonIsNotRetried() {
        FakeLrclib server({{200, "<html>not json</html>"}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QString err;
        QVERIFY(Lrclib::get("search", QUrlQuery("q=x"), &err).isNull());
        QCOMPARE(err, QString("bad response"));
        QCOMPARE(server.requests.size(), 1);
    }

    void getWorksOffTheGuiThread() {
        FakeLrclib server({{200, R"([{"id": 4}])"}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QJsonValue got;
        QString err = "x";
        std::unique_ptr<QThread> worker(QThread::create([&] { got = Lrclib::get("search", QUrlQuery("q=x"), &err); }));
        worker->start();
        QTRY_VERIFY_WITH_TIMEOUT(worker->isFinished(), 20000); // this thread serves the requests meanwhile
        QCOMPARE(got, QJsonValue(QJsonArray{QJsonObject{{"id", 4}}}));
        QVERIFY(err.isEmpty());
    }

    void queryValuesAreEncodedLikeUrlencode() {
        FakeLrclib server({{200, "[]"}});
        Lrclib::setGetter({});
        Lrclib::setBaseUrl(server.base());
        QUrlQuery q;
        q.setQueryItems({{"artist_name", "AC/DC & Co"}, {"track_name", "C++ = 100%"}});
        QString err;
        QCOMPARE(Lrclib::get("search", q, &err), QJsonValue(QJsonArray()));
        // urllib.parse.urlencode({...}) gives exactly this
        QVERIFY2(server.requests[0].startsWith(
                     "GET /api/search?artist_name=AC%2FDC+%26+Co&track_name=C%2B%2B+%3D+100%25 HTTP/1.1\r\n"),
                 server.requests[0].constData());
    }

    // ------------------------------------------------------------ LRC

    void plausibleEnds() {
        QVERIFY(Lrclib::plausible("[00:10.00] a\n[03:00.00] b\n", 200));  // ends 20 s before the file
        QVERIFY(Lrclib::plausible("[00:37.72] a\n[03:04.00] b\n", 243));  // Midnight City: 59 s sax outro is fine
        QVERIFY(Lrclib::plausible("[00:10.00] a\n[01:41.00] b\n", 200));  // just past halfway
        QVERIFY(!Lrclib::plausible("[00:10.00] a\n[03:30.00] b\n", 200)); // starts after the file ends
        QVERIFY(!Lrclib::plausible("[00:10.00] a\n[02:00.00] b\n", 288)); // stops before halfway: another cut
        QVERIFY(Lrclib::plausible("no stamps at all\n", 200));
        QVERIFY(Lrclib::plausible("[04:40.00] last\n", 0));
        QVERIFY(Lrclib::plausible("<00:10.00>a <00:11.00>b\n<02:30.00>c\n", 200)); // word stamps count too
        QVERIFY(!Lrclib::plausible("<00:10.00>a\n<03:30.00>c\n", 200));
    }

    void plainOnlyIsSpreadAndFlagged() {
        const QString text = Lrclib::toLrc(candidate(), 100);
        for (const char *tag : {"[ar:Marracash]", "[ti:Stupido]", "[al:Persona]", "[length:01:40]", "[re:lrclib #7]",
                                "[kk:untimed]", "[kk:suspect]"})
            QVERIFY2(text.contains(tag), tag);
        QVERIFY(!text.contains("[offset:"));
        const Lyrics::Lines lines = Lyrics::parseLrc(text);
        QCOMPARE(lineTexts(lines), QStringList({"One", "Two", "Three"}));
        QCOMPARE(lineStarts(lines), QList<int>({8, 50, 92})); // 8% .. 92% of 100 s
    }

    void plainWithoutLengthUsesFourSecondsALine() {
        QCOMPARE(lineStarts(Lyrics::parseLrc(Lrclib::toLrc(candidate(), 0))), QList<int>({4, 8, 12}));
        QVERIFY(!Lrclib::toLrc(candidate(), 0).contains("[length:"));
    }

    void plainLrcTextMatchesPython() {
        // lrclib.to_lrc(candidate(), 100) and (candidate(), 0) on the Python app
        QCOMPARE(Lrclib::toLrc(candidate(), 100),
                 QString("[ar:Marracash]\n[ti:Stupido]\n[al:Persona]\n[length:01:40]\n[re:lrclib #7]\n[kk:untimed]\n"
                         "[kk:suspect]\n[00:08.00] One\n[00:50.00] Two\n[01:32.00] Three\n"));
        QCOMPARE(Lrclib::toLrc(candidate({{"lyrics", "a\r\nb\rc\n"}}), 0),
                 QString("[ar:Marracash]\n[ti:Stupido]\n[al:Persona]\n[re:lrclib #7]\n[kk:untimed]\n[kk:suspect]\n"
                         "[00:04.00] a\n[00:08.00] b\n[00:12.00] c\n"));
    }

    void syncedKeptVerbatimUnlessImplausible() {
        const QJsonObject good = candidate({{"synced", true}, {"lyrics", "[00:12.00] a\n[04:30.00] b\n"}});
        const QString text = Lrclib::toLrc(good, 288);
        QVERIFY(text.contains("[00:12.00] a"));
        QVERIFY(!text.contains("[kk:"));
        const QJsonObject outro = candidate({{"synced", true}, {"lyrics", "[00:12.00] a\n[03:48.00] b\n"}});
        QVERIFY(!Lrclib::toLrc(outro, 288).contains("[kk:")); // a 60 s outro is normal
        const QJsonObject bad = candidate({{"synced", true}, {"lyrics", "[00:12.00] a\n[02:00.00] b\n"}});
        QVERIFY(Lrclib::toLrc(bad, 288).contains("[kk:suspect]")); // stops before halfway
        QVERIFY(!Lrclib::toLrc(bad, 288).contains("[kk:untimed]"));
        QCOMPARE(text, QString("[ar:Marracash]\n[ti:Stupido]\n[al:Persona]\n[length:04:48]\n[re:lrclib #7]\n"
                               "[00:12.00] a\n[04:30.00] b\n"));
    }

    void findInfoStrings() {
        auto find = [](const QJsonArray &records, double dur = 288) {
            Lrclib::setGetter(serving(records));
            return Lrclib::find("Marracash", "Stupido", dur);
        };
        const QJsonObject good = with(Synced, {{"syncedLyrics", "[00:12.00] Prima riga\n[04:30.00] Seconda\n"}});
        auto [text, info] = find({good});
        QCOMPARE(info, QString("Marracash - Stupido"));
        QVERIFY(text.contains("[ar:Marracash]"));
        QCOMPARE(find({with(Synced, {{"syncedLyrics", QJsonValue::Null}})}).second,
                 QString("Marracash - Stupido (untimed)"));
        QCOMPARE(find({Synced}).second, QString("Marracash - Stupido (suspect)")); // ends 20 s in: 268 s of silence
        QVERIFY(find({Far}).first.isNull());                                       // 112 s off
        Lrclib::setGetter([](const QString &, const QUrlQuery &, QString *) -> QJsonValue { return QJsonValue::Null; });
        QCOMPARE(Lrclib::find("A", "B", 100), qMakePair(QString(), QString("no match")));
        Lrclib::setGetter([](const QString &, const QUrlQuery &, QString *e) -> QJsonValue {
            *e = "service unavailable";
            return QJsonValue::Null;
        });
        QCOMPARE(Lrclib::find("A", "B", 100), qMakePair(QString(), QString("service unavailable")));
    }

    void findNeverPicksAnotherSinger() {
        const QJsonObject good = with(Synced, {{"syncedLyrics", "[00:12.00] Prima riga\n[04:30.00] Seconda\n"}});
        const QJsonObject other = with(good, {{"artistName", "Miach"}});
        Lrclib::setGetter(serving({other}));
        QCOMPARE(Lrclib::find("Marracash", "Stupido", 288), qMakePair(QString(), QString("no match")));
        Lrclib::setGetter(serving({good}));
        QCOMPARE(Lrclib::find("Marracasch", "Stupido", 288).second, QString("Marracash - Stupido")); // typo in the name
        QVERIFY(Lrclib::sameArtist("Fedezz", "Fedez"));
        QVERIFY(!Lrclib::sameArtist("Coma Cose", "Miach"));
        QVERIFY(Lrclib::sameArtist("Firba", "Fibra"));
        QVERIFY(Lrclib::sameArtist("", "Anyone"));
    }

    void nullAlbumTextIsDropped() {
        const QJsonObject rec = with(Synced, {{"albumName", "null"}, {"syncedLyrics", "[00:12.00] a\n[04:30.00] b\n"}});
        Lrclib::setGetter(serving({rec}));
        QString err;
        const QJsonObject c = Lrclib::candidates("Marracash", "Stupido", 288, &err).first();
        QCOMPARE(c.value("album").toString(), QString());
        QVERIFY(!Lrclib::toLrc(c, 288).contains("[al:"));
    }

    void lengthAsksFfprobe() {
        QCOMPARE(Lrclib::length(TEST_DATA "/does-not-exist.mp3"), 0.0);
        Lrclib::setLength([](const QString &) { return 42.5; });
        QCOMPARE(Lrclib::length("anything"), 42.5);
    }
};

QTEST_MAIN(LrclibTests)
#include "lrclib_tests.moc"
