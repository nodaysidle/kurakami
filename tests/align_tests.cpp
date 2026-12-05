// Speech-recognition timing (src/align.cpp) and the difflib port under it.
// No faster-whisper needed: transcripts are hand-made. Expected values come
// from running kuraoke_kami/align.py and Python's difflib on the same input.

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtTest>

#include "align.h"
#include "difflib.h"

namespace {

// seg({{"Hello", 1.0}, ...}) -> one transcript segment; words keep a leading
// space like the recogniser's.
QJsonObject seg(const QList<QPair<QString, double>> &words) {
    QJsonArray ws;
    QStringList text;
    for (qsizetype i = 0; i < words.size(); ++i) {
        const auto &[w, s] = words[i];
        ws.append(QJsonObject{{"w", (i ? QStringLiteral(" ") : QString()) + w}, {"s", s}, {"e", s + 0.3}});
        text.append(w);
    }
    return QJsonObject{{"start", words.first().second},
                       {"end", words.last().second + 0.3},
                       {"text", text.join(u' ')},
                       {"words", ws}};
}

QStringList texts(const Align::TimedLine &line) {
    QStringList out;
    for (const auto &w : line)
        out.append(w.text);
    return out;
}

QList<double> times(const Align::TimedLine &line) {
    QList<double> out;
    for (const auto &w : line)
        out.append(w.time);
    return out;
}

QString blocks(const QList<Difflib::Block> &list) {
    QStringList out;
    for (const auto &b : list)
        out.append(QStringLiteral("(%1,%2,%3)").arg(b.a).arg(b.b).arg(b.size));
    return out.join(u' ');
}

// The words of one LRC line, without its stamps.
QStringList lrcWords(const QString &line) {
    QString text = line;
    text.remove(QRegularExpression(QStringLiteral(R"(\[\d+:\d+\.\d+\]|<\d+:\d+\.\d+>)")));
    return text.split(u' ', Qt::SkipEmptyParts);
}

} // namespace

class AlignTests : public QObject {
    Q_OBJECT

private slots:
    // ------------------------------------------------------------ TextLines
    void textLinesStripsStampsTagsAndSections() {
        const QString src = QStringLiteral(
            "[ar:X]\n[kk:untimed]\n[offset:250]\n[Verse 1]\n[00:01.00] Iron rattles\n<00:02.00>The <00:02.50>glass\n\n"
            "(Chorus)\nPlain line\n(Ah)\n(Only the storm)\n");
        QCOMPARE(Align::textLines(src),
                 (QStringList{"Iron rattles", "The glass", "Plain line", "(Ah)", "(Only the storm)"}));
    }

    void textLinesFollowsPythonLineBreaksSpacesAndCase() {
        // \r\n, \r, \v and U+2028 break lines; NBSP and EM SPACE are spaces;
        // re.I lets K (Kelvin), ı and ſ match k, i and s; \d takes Arabic-Indic digits.
        const QString src = QString::fromUtf8(
            "a\r\nb\rc\vd e\n   x  y  \n(PRE-CHORUS x2)\n(Prechorus)\n(Bridge) sung\n[Ar:Y]\n"
            "[00:05]tail\n[1:2] \n[Key:x]\n(ıntro)\n(ſolo)\n(rit.)\n[١٢:٣٤]words");
        QCOMPARE(Align::textLines(src), (QStringList{"a", "b", "c", "d", "e", "x y", "(Bridge) sung", "tail", "words"}));
    }

    // ---------------------------------------------------------------- Align
    void knownWordsTakeHeardTimes() {
        const QStringList lines{"Iron rattles against the frost", "The glass is cold"};
        const QJsonArray segs{seg({{"Iron", 10.0}, {"rattles", 10.5}, {"against", 11.0}, {"the", 11.4}, {"frost", 11.8}}),
                              seg({{"The", 14.0}, {"glass", 14.4}, {"is", 14.8}, {"cold", 15.2}})};
        const Align::Result r = Align::align(lines, segs);
        QCOMPARE(r.share, 1.0);
        QCOMPARE(r.hit, (QList<bool>{true, true}));
        QCOMPARE(texts(r.lines[1]), (QStringList{"The", "glass", "is", "cold"}));
        QCOMPARE(r.lines[1][0].time, 14.0);
        QCOMPARE(times(r.lines[0]), (QList<double>{10.0, 10.5, 11.0, 11.4, 11.8}));
    }

    void misheardWordIsInterpolated() {
        const Align::Result r =
            Align::align({"The glass is cold"}, {seg({{"The", 1.0}, {"grass", 2.0}, {"is", 3.0}, {"cold", 4.0}})});
        QCOMPARE(r.lines[0][1].time, 2.0);   // 'glass' between 'The' (1.0) and 'is' (3.0)
        QCOMPARE(r.share, 0.75);
    }

    void unheardLinesShareTheGapInOrder() {
        const QStringList lines{"one two", "la la la", "oh oh", "three four"};
        const Align::Result r =
            Align::align(lines, {seg({{"one", 10.0}, {"two", 10.5}}), seg({{"three", 30.0}, {"four", 30.5}})});
        QCOMPARE(r.hit, (QList<bool>{true, false, false, true}));
        QList<double> starts;
        for (const auto &ln : r.lines)
            starts.append(ln[0].time);
        QList<double> sorted = starts;
        std::sort(sorted.begin(), sorted.end());
        QCOMPARE(starts, sorted);
        QVERIFY(10.5 < starts[1] && starts[1] < starts[2] && starts[2] < 30.0);
        // The exact times Python gives.
        QCOMPARE(times(r.lines[1]), (QList<double>{22.0, 23.04, 24.080000000000002}));
        QCOMPARE(times(r.lines[2]), (QList<double>{25.9, 27.459999999999997}));
        QCOMPARE(r.share, 4.0 / 9.0);
    }

    void unheardLinesBeforeAndAfterTheHeardOnes() {
        const QStringList lines{"la la", "one two", "la", "", "three", "da da da"};
        const Align::Result r =
            Align::align(lines, {seg({{"one", 10.0}, {"two", 10.5}}), seg({{"three", 20.0}})});
        QCOMPARE(r.hit, (QList<bool>{false, true, false, false, true, false}));
        QCOMPARE(times(r.lines[0]), (QList<double>{6.0, 7.5200000000000005}));
        QCOMPARE(times(r.lines[2]), (QList<double>{12.0}));
        QVERIFY(r.lines[3].isEmpty());
        QCOMPARE(times(r.lines[5]), (QList<double>{20.4, 21.466666666666665, 22.53333333333333}));
        QCOMPARE(r.share, 1.0 / 3.0);
    }

    void nothingHeardOrNothingKnown() {
        Align::Result r = Align::align({"a b", "c"}, {});
        QCOMPARE(times(r.lines[0]), (QList<double>{0.0, 1.6}));
        QCOMPARE(times(r.lines[1]), (QList<double>{4.0}));
        QCOMPARE(r.share, 0.0);
        QCOMPARE(r.hit, (QList<bool>{false, false}));
        r = Align::align({}, {seg({{"x", 1.0}})});
        QVERIFY(r.lines.isEmpty());
        QCOMPARE(r.share, 0.0);
    }

    void resultIsWordTimedLrcTheAppReads() {
        const Align::Result r = Align::align({"Hello world"}, {seg({{"Hello", 5.0}, {"world", 5.5}})});
        const QString text = Align::toLrc({"[ar:A]", "[ti:B]"}, r.lines);
        QCOMPARE(text, QStringLiteral("[ar:A]\n[ti:B]\n[00:05.00]<00:05.00>Hello <00:05.50>world\n"));
        const QString line = text.split(u'\n')[2];
        QCOMPARE(lrcWords(line), (QStringList{"Hello", "world"}));
    }

    void transcriptWordsAreNormalisedAndSkipEmpties() {
        const QJsonArray segs{seg({{"Don't", 1.0}, {QString::fromUtf8("—"), 1.5}, {"STOP!", 2.0}}),
                              QJsonObject{{"words", QJsonValue::Null}}, QJsonObject{}};
        const QList<Align::Word> words = Align::transcriptWords(segs);
        QCOMPARE(words.size(), 2);
        QCOMPARE(words[0].text, QStringLiteral("dont"));
        QCOMPARE(words[0].time, 1.0);
        QCOMPARE(words[1].text, QStringLiteral("stop"));
        QCOMPARE(words[1].time, 2.0);
    }

    // ----------------------------------------------------------- stamp, norm
    void stampMatchesPythonFormatting_data() {
        QTest::addColumn<double>("t");
        QTest::addColumn<QString>("want");
        QTest::newRow("zero") << 0.0 << "00:00.00";
        QTest::newRow("negative") << -3.0 << "00:00.00";
        QTest::newRow("rounds up to 60") << 59.999 << "00:60.00";
        QTest::newRow("59.994") << 59.994 << "00:59.99";
        QTest::newRow("half even 61.125") << 61.125 << "01:01.12";
        QTest::newRow("0.005") << 0.005 << "00:00.01";
        QTest::newRow("2.675") << 2.675 << "00:02.67";
        QTest::newRow("3599.995") << 3599.995 << "59:59.99";
        QTest::newRow("100 minutes") << 6000.0 << "100:00.00";
        QTest::newRow("long") << 123456.789 << "2057:36.79";
    }
    void stampMatchesPythonFormatting() {
        QFETCH(double, t);
        QFETCH(QString, want);
        QCOMPARE(Align::stamp(t), want);
    }

    void normMatchesPython_data() {
        QTest::addColumn<QString>("word");
        QTest::addColumn<QString>("want");
        const auto row = [](const char *name, const char *word, const char *want) {
            QTest::newRow(name) << QString::fromUtf8(word) << QString::fromUtf8(want);
        };
        row("apostrophe", "Don't!", "dont");
        row("accent", "Café", "café");
        row("combining accent dropped", "Café", "cafe");
        row("final sigma", "ΟΔΟΣ", "οδος");
        row("sigma inside and at the end", "ΣΑΣ", "σας");
        row("lone sigma", "Σ", "σ");
        row("sigma before apostrophe", "ΑΣ'", "ας");
        row("underscore and digit", "naïve_1", "naïve_1");
        row("arabic-indic digit", "٣rd", "٣rd");
        row("dotted capital I", "İstanbul", "istanbul");
        row("sharp s", "Straße", "straße");
        row("dash only", "—", "");
        row("connector punctuation", "a‿b", "ab");
        row("roman numeral", "Ⅳ", "ⅳ");
        row("emoji", "\U0001F600x", "x");
    }
    void normMatchesPython() {
        QFETCH(QString, word);
        QFETCH(QString, want);
        QCOMPARE(Align::norm(word), want);
    }

    // ----------------------------------------------------------- Transcript
    void transcriptBecomesLinesWithGluedApostrophes() {
        const QJsonObject s{{"start", 0},
                            {"end", 3},
                            {"text", ""},
                            {"words", QJsonArray{QJsonObject{{"w", "Questa"}, {"s", 0.0}, {"e", 0.3}},
                                                 QJsonObject{{"w", QString::fromUtf8(" è")}, {"s", 0.4}, {"e", 0.5}},
                                                 QJsonObject{{"w", " dell"}, {"s", 0.6}, {"e", 0.8}},
                                                 QJsonObject{{"w", "'amico"}, {"s", 0.9}, {"e", 1.2}}}}};
        const QString text = Align::transcriptLrc({"[ar:X]"}, {s});
        QCOMPARE(text, QString::fromUtf8("[ar:X]\n[00:00.00]<00:00.00>Questa<00:00.40> è<00:00.60> dell<00:00.90>'amico\n"));
        QString line = text.split(u'\n')[1];
        line.remove(QRegularExpression(QStringLiteral(R"(\[\d+:\d+\.\d+\]|<\d+:\d+\.\d+>)")));
        QCOMPARE(line.trimmed(), QString::fromUtf8("Questa è dell'amico"));
    }

    void longSegmentIsCutAtTheLongestPauseBeforeACapital() {
        const QJsonObject s = seg({{"Questa", 0.0}, {QString::fromUtf8("è"), 0.4}, {"la", 0.6}, {"canzone", 0.8},
                                   {"dell'amico", 1.2}, {"perso", 1.6}, {"Quello", 3.3}, {"col", 3.6},
                                   {"destino", 3.9}, {"messo", 4.3}});
        const auto parts = Align::transcriptLines({s});
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts[0][0].start, 0.0);
        QCOMPARE(parts[1][0].start, 3.3);
        QCOMPARE(parts[0].size(), 6);
        QCOMPARE(parts[1].size(), 4);
    }

    void equalPausesCutAtTheFirstCapital() {
        const QJsonObject s = seg({{"aaaa", 0.0}, {"bbbb", 1.0}, {"Cccc", 2.0}, {"dddd", 3.0}, {"Eeee", 4.0},
                                   {"ffff", 5.0}, {"gggggggggggggggggggggggg", 6.0}});
        const auto parts = Align::transcriptLines({s});
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts[1][0].text, QStringLiteral(" Eeee"));
        QCOMPARE(parts[0].size(), 4);
    }

    void longSegmentWithoutCapitalsStaysWhole() {
        QList<QPair<QString, double>> words;
        for (int i = 0; i < 10; ++i)
            words.append({QStringLiteral("word%1").arg(i), double(i)});
        const QJsonArray segs{seg(words), QJsonObject{{"words", QJsonArray{QJsonObject{{"w", " "}, {"s", 1}, {"e", 2}}}}},
                              QJsonObject{{"words", QJsonValue::Null}}};
        const auto parts = Align::transcriptLines(segs);
        QCOMPARE(parts.size(), 1);
        QCOMPARE(parts[0].size(), 10);
    }

    // -------------------------------------------------------------- difflib
    void matchingBlocksMatchPython_data() {
        QTest::addColumn<QStringList>("a");
        QTest::addColumn<QStringList>("b");
        QTest::addColumn<QString>("want");
        QTest::newRow("repeated, earliest in a") << QStringList{"a", "b", "a", "b"} << QStringList{"b", "a"} << "(1,0,2)";
        QTest::newRow("repeated, first pair") << QStringList{"a", "b", "a", "b"} << QStringList{"a", "b"} << "(0,0,2)";
        QTest::newRow("moved word") << QStringList{"x", "a", "b"} << QStringList{"a", "b", "x"} << "(1,0,2)";
        QTest::newRow("runs") << QStringList{"a", "a", "a"} << QStringList{"a", "a"} << "(0,0,2)";
        QTest::newRow("earliest in b") << QStringList{"b", "a"} << QStringList{"a", "b", "a", "b"} << "(0,1,2)";
        QTest::newRow("gap") << QStringList{"a", "b", "c", "d"} << QStringList{"a", "x", "c", "d"} << "(0,0,1) (2,2,2)";
        QTest::newRow("empty a") << QStringList{} << QStringList{"a"} << "";
        QTest::newRow("empty b") << QStringList{"a"} << QStringList{} << "";
        QTest::newRow("la la") << QStringList{"la", "la", "oh", "la"} << QStringList{"oh", "la", "la", "la", "oh"}
                               << "(0,2,3)";
        QTest::newRow("misheard") << QStringList{"the", "glass", "is", "cold"}
                                  << QStringList{"the", "grass", "is", "cold"} << "(0,0,1) (2,2,2)";
    }
    void matchingBlocksMatchPython() {
        QFETCH(QStringList, a);
        QFETCH(QStringList, b);
        QFETCH(QString, want);
        QCOMPARE(blocks(Difflib::matchingBlocks(a, b)), want);
    }

    void ratioMatchesPython_data() {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<double>("want");
        const auto row = [](const char *a, const char *b, double want) {
            QTest::newRow(QByteArray(a).append(" / ").append(b).constData())
                << QString::fromUtf8(a) << QString::fromUtf8(b) << want;
        };
        row("The Beatles", "Beatles", 0.7777777777777778);
        row("the beatles", "beatles", 0.7777777777777778);
        row("Beyoncé", "Beyonce", 0.8571428571428571);
        row("Motörhead", "Motorhead", 0.8888888888888888);
        row("Sigur Rós", "Sigur Ros", 0.8888888888888888);
        row("AC/DC", "ACDC", 0.8888888888888888);
        row("Queen", "Queens of the Stone Age", 0.35714285714285715);
        row("", "", 1.0);
        row("", "abc", 0.0);
        row("abc", "abc", 1.0);
    }
    void ratioMatchesPython() {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(double, want);
        QCOMPARE(Difflib::ratio(a, b), want);
    }

    void ratioJunksPopularCharactersInLongStrings() {
        // len(b) >= 200: characters in more than 1% of b are left out, as in
        // Python (autojunk=False would give 0.17).
        const QString a = QStringLiteral("ab").repeated(150);
        const QString b = QString(250, u'a') + QString(50, u'b');
        QCOMPARE(Difflib::ratio(a, b), 0.0033333333333333335);
    }
};

QTEST_MAIN(AlignTests)
#include "align_tests.moc"
