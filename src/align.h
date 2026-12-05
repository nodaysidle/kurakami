#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

// Speech-recognition timing: a word-timestamped transcript
// ([{"start", "end", "text", "words": [{"w", "s", "e"}]}], as share/kurakami/
// whisper_words.py prints it) turned into word-timed LRC.
namespace Align {

QString stamp(double t);                 // "mm:ss.xx"
QString norm(const QString &word);       // lowercased, non-word characters removed
// Plain sung lines from an .lrc or tag lyrics: stamps, LRC tags and [Verse] headers removed.
QStringList textLines(const QString &text);

struct Word {
    QString text;
    double time = 0;
};
// The transcript's recognisable words in order: norm(word) and its start time.
QList<Word> transcriptWords(const QJsonArray &segments);
using TimedLine = QList<Word>;
struct Result {
    QList<TimedLine> lines;
    double share = 0;        // share of the known words the transcript matched
    QList<bool> hit;         // per line: did any of its words match
};
Result align(const QStringList &lines, const QJsonArray &segments);
QString toLrc(const QStringList &header, const QList<TimedLine> &timed);

struct HeardWord {
    QString text;   // as heard, with its leading space
    double start = 0;
    double end = 0;
};
QList<QList<HeardWord>> transcriptLines(const QJsonArray &segments, int width = 45);
QString transcriptLrc(const QStringList &header, const QJsonArray &segments);

} // namespace Align
