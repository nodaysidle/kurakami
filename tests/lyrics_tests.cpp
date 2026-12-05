// Lyric and MIDI parsing, checked against golden files the Python Kuraoke Kami
// made (tests/data/lyrics/golden.json and the .mid files beside it), so the
// port reads every song the way the old app did.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "lyrics.h"
#include "testutil.h"

using namespace Lyrics;

namespace {

const QString Dir = QStringLiteral(TEST_DATA "/lyrics/");

QJsonObject golden() {
    static const QJsonObject g = QJsonDocument::fromJson(testutil::readFile(Dir + "golden.json")).object();
    return g;
}

// Lines as [[[start, end, text], ...], ...], like Python's json.dumps of them.
QJsonArray toJson(const Lines &lines) {
    QJsonArray out;
    for (const Line &line : lines) {
        QJsonArray l;
        for (const Token &t : line)
            l.append(QJsonArray{t.start, t.end, t.text});
        out.append(l);
    }
    return out;
}

// Equal within floating-point noise, with a readable message when not.
bool sameLines(const Lines &got, const QJsonArray &want, QString *why) {
    const QJsonArray have = toJson(got);
    if (have.size() != want.size()) {
        *why = QString("%1 lines, want %2: %3").arg(have.size()).arg(want.size()).arg(QString::fromUtf8(QJsonDocument(have).toJson(QJsonDocument::Compact)));
        return false;
    }
    for (int i = 0; i < have.size(); ++i) {
        const QJsonArray a = have[i].toArray(), b = want[i].toArray();
        if (a.size() != b.size()) {
            *why = QString("line %1 has %2 tokens, want %3").arg(i).arg(a.size()).arg(b.size());
            return false;
        }
        for (int k = 0; k < a.size(); ++k) {
            const QJsonArray x = a[k].toArray(), y = b[k].toArray();
            if (qAbs(x[0].toDouble() - y[0].toDouble()) > 1e-9 || qAbs(x[1].toDouble() - y[1].toDouble()) > 1e-9
                || x[2].toString() != y[2].toString()) {
                *why = QString("line %1 token %2: %3 want %4").arg(i).arg(k)
                           .arg(QString::fromUtf8(QJsonDocument(x).toJson(QJsonDocument::Compact)),
                                QString::fromUtf8(QJsonDocument(y).toJson(QJsonDocument::Compact)));
                return false;
            }
        }
    }
    return true;
}

#define COMPARE_LINES(got, want) do { QString why; QVERIFY2(sameLines(got, want, &why), qPrintable(why)); } while (0)

Line L(double s, double e) { return {{s, e, "x"}}; }

} // namespace

class LyricsTests : public QObject {
    Q_OBJECT

private slots:
    void midiFiles_data() {
        QTest::addColumn<QString>("name");
        for (const char *n : {"song.mid", "song.kar", "track2.mid", "tempo.mid", "notes.mid"})
            QTest::newRow(n) << QString(n);
    }
    void midiFiles() {
        QFETCH(QString, name);
        const QJsonObject want = golden().value(name).toObject();
        QString error;
        const Smf smf = readSmf(testutil::readFile(Dir + name), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        COMPARE_LINES(name == "notes.mid" ? chorusMidLyrics(smf) : midiLyrics(smf), want.value("lines").toArray());

        const QStringList groups = midiGroups(smf.tracks);
        QCOMPARE(QJsonArray::fromStringList(groups), want.value("groups").toArray());
        // Split stems are byte for byte what Python wrote: the stem cache and
        // fluidsynth see the same files.
        const auto parts = splitMidi(smf, groups);
        QCOMPARE(QJsonArray::fromStringList(parts.keys()), want.value("parts").toArray());
        for (auto it = parts.begin(); it != parts.end(); ++it)
            QCOMPARE(it.value(), testutil::readFile(Dir + name + "." + it.key() + ".mid"));

        const auto tempo = smfTempo(smf);
        for (const QJsonValue &p : want.value("tempo").toArray())
            QCOMPARE(tempo(p.toArray()[0].toInteger()), p.toArray()[1].toDouble());
    }

    void writeReadRoundTrip() {
        const QByteArray data = testutil::readFile(Dir + "song.mid");
        const Smf smf = readSmf(data);
        QCOMPARE(writeSmf(smf.division, smf.tracks), data);
    }

    void badMidiIsAnErrorNotACrash() {
        QString error;
        QVERIFY(readSmf("RIFF....", &error).tracks.isEmpty());
        QCOMPARE(error, QString("not a MIDI file"));
        QByteArray smpte = testutil::readFile(Dir + "song.mid");
        smpte[12] = char(0xE7);
        readSmf(smpte, &error);
        QCOMPARE(error, QString("SMPTE-timed MIDI is not supported"));
        // Cut anywhere: never reads past the end.
        const QByteArray whole = testutil::readFile(Dir + "song.kar");
        for (int n = 14; n < whole.size(); n += 7)
            midiLyrics(readSmf(whole.left(n)));
    }

    void charts() {
        const QJsonObject all = golden().value("charts").toObject();
        for (auto it = all.begin(); it != all.end(); ++it) {
            const QJsonObject c = it.value().toObject();
            COMPARE_LINES(chartLyrics(c.value("text").toString()), c.value("lines").toArray());
        }
    }

    void lrc() {
        for (const QJsonValue &v : golden().value("lrc").toArray()) {
            const QJsonObject c = v.toObject();
            const QString text = c.value("text").toString();
            COMPARE_LINES(parseLrc(text), c.value("lines").toArray());
            QCOMPARE(lrcKind(text), c.value("kind").toString());
            QCOMPARE(lrcGetOffset(text), c.value("offset").toDouble());
            QCOMPARE(lrcIsSuspect(text), c.value("suspect").toBool());
        }
    }

    void lrcSetOffsetKeepsEveryOtherByte() {
        for (const QJsonValue &v : golden().value("set_offset").toArray()) {
            const QJsonObject c = v.toObject();
            QCOMPARE(lrcSetOffset(c.value("text").toString(), c.value("seconds").toDouble()), c.value("out").toString());
        }
        const QString t = "[ar:A$AP Rocky]\n[ti:Everyday]\n[00:01.00]First line\n[00:05.00]Second line\n";
        const QString s = lrcSetOffset(t, 29.95);
        QCOMPARE(lrcGetOffset(s), 29.95);
        QCOMPARE(lrcSetOffset(s, 29.95), s);
        QCOMPARE(lrcSetOffset(s, 0), t);
    }

    void iniAndLineBuilding() {
        for (const QJsonValue &v : golden().value("ini").toArray()) {
            const QJsonObject c = v.toObject();
            const auto ini = parseIni(c.value("text").toString());
            const QJsonObject want = c.value("out").toObject();
            QCOMPARE(ini.size(), want.size());
            for (auto it = want.begin(); it != want.end(); ++it)
                QCOMPARE(ini.value(it.key()), it.value().toString());
        }
        const QJsonObject b = golden().value("build").toObject();
        QList<RawToken> toks;
        for (const QJsonValue &v : b.value("in").toArray())
            toks.append({v.toArray()[0].toDouble(), v.toArray()[1].toString(), v.toArray()[2].toBool()});
        COMPARE_LINES(buildLines(toks), b.value("lines").toArray());
    }

    // web/lyricpage.js's cases.
    void pageFlipsEarlyButNeverWipesASungLine() {
        auto page = [](const Lines &l, double t) { const Page p = pickPage(l, t); return QPair<int, int>(p.now, p.page); };
        Lines lines{L(0, 2), L(2, 4)};
        QCOMPARE(page(lines, 1.0), qMakePair(0, 0));
        QCOMPARE(page(lines, 3.0), qMakePair(1, 0));
        lines = {L(0, 2), L(2, 4), L(4, 6)};
        QCOMPARE(page(lines, 3.9), qMakePair(1, 0));
        QCOMPARE(page(lines, 4.0), qMakePair(2, 2));
        lines = {L(0, 2), L(2, 4), L(10, 12)};
        QCOMPARE(page(lines, 8.4), qMakePair(1, 0));
        QCOMPARE(page(lines, 8.5), qMakePair(1, 2));
        QCOMPARE(page(lines, -1), qMakePair(0, 0));
        QCOMPARE(page({L(0, 1)}, 5), qMakePair(0, 0));
        QCOMPARE(page({}, 5), qMakePair(0, 0));
    }

    void countInOnlyAfterALongBreak() {
        const Lines lines{L(8, 10), L(11, 12), L(20, 21)};
        QCOMPARE(countInDots(lines, 0), 0);    // 8 s away
        QCOMPARE(countInDots(lines, 4.5), 3);  // 3.5 s before the first line
        QCOMPARE(countInDots(lines, 6.5), 2);
        QCOMPARE(countInDots(lines, 7.9), 1);
        QCOMPARE(countInDots(lines, 9), 0);    // next line follows 1 s after: no dots
        QCOMPARE(countInDots(lines, 17), 3);   // 8 s break before line 3
        QCOMPARE(countInDots(lines, 25), 0);   // song over
    }

    void lineTextForQml() {
        const Line line{{0, 1, "Hel"}, {1, 2, "lo "}};
        QCOMPARE(lineText(line), QString("Hello"));
        QCOMPARE(toVariant(line).first().toMap().value("text").toString(), QString("Hel"));
    }
};

QTEST_MAIN(LyricsTests)
#include "lyrics_tests.moc"
