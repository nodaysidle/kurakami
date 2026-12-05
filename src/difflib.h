#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// The parts of Python's difflib.SequenceMatcher the lyrics code relies on,
// with the same results (longest matching block first, leftmost on ties).
namespace Difflib {
struct Block {
    int a = 0;
    int b = 0;
    int size = 0;
};
// SequenceMatcher(None, a, b, autojunk=False).get_matching_blocks(), without
// the closing zero-size block.
QList<Block> matchingBlocks(const QStringList &a, const QStringList &b);
// SequenceMatcher(None, a, b).ratio() for short strings (under 200 characters,
// where autojunk changes nothing).
double ratio(const QString &a, const QString &b);
}
