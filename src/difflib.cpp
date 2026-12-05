#include "difflib.h"

#include <QHash>

#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace {

// Python's SequenceMatcher with isjunk=None, on sequences of ints (interned
// words or code points). With autojunk, elements of b that are more than 1% of
// a b of 200+ items are "popular" and left out of the index, as in Python.
class Matcher {
public:
    Matcher(std::vector<int> a, std::vector<int> b, bool autojunk) : m_a(std::move(a)), m_b(std::move(b)) {
        for (int j = 0; j < int(m_b.size()); ++j)
            m_b2j[m_b[j]].push_back(j);
        const int n = int(m_b.size());
        if (autojunk && n >= 200) {
            const size_t ntest = size_t(n / 100 + 1);
            for (auto it = m_b2j.begin(); it != m_b2j.end();) {
                if (it->second.size() > ntest)
                    it = m_b2j.erase(it);
                else
                    ++it;
            }
        }
    }

    // find_longest_match: the longest block, the earliest in a on ties, then
    // the earliest in b. No element is junk, so the junk extensions are no-ops;
    // the non-junk extensions grow a block over popular elements.
    Difflib::Block longest(int alo, int ahi, int blo, int bhi) const {
        int besti = alo, bestj = blo, bestsize = 0;
        std::unordered_map<int, int> j2len;
        std::unordered_map<int, int> newj2len;
        for (int i = alo; i < ahi; ++i) {
            newj2len.clear();
            const auto found = m_b2j.find(m_a[i]);
            if (found != m_b2j.end()) {
                for (int j : found->second) {
                    if (j < blo)
                        continue;
                    if (j >= bhi)
                        break;
                    const auto prev = j2len.find(j - 1);
                    const int k = (prev == j2len.end() ? 0 : prev->second) + 1;
                    newj2len[j] = k;
                    if (k > bestsize) {
                        besti = i - k + 1;
                        bestj = j - k + 1;
                        bestsize = k;
                    }
                }
            }
            std::swap(j2len, newj2len);
        }
        while (besti > alo && bestj > blo && m_a[besti - 1] == m_b[bestj - 1]) {
            --besti;
            --bestj;
            ++bestsize;
        }
        while (besti + bestsize < ahi && bestj + bestsize < bhi && m_a[besti + bestsize] == m_b[bestj + bestsize])
            ++bestsize;
        return {besti, bestj, bestsize};
    }

    // get_matching_blocks without the closing (len(a), len(b), 0).
    QList<Difflib::Block> blocks() const {
        const int la = int(m_a.size()), lb = int(m_b.size());
        std::vector<std::tuple<int, int, int, int>> queue{{0, la, 0, lb}};
        std::vector<std::tuple<int, int, int>> found;
        while (!queue.empty()) {
            const auto [alo, ahi, blo, bhi] = queue.back();
            queue.pop_back();
            const Difflib::Block x = longest(alo, ahi, blo, bhi);
            const int i = x.a, j = x.b, k = x.size;
            if (k) {
                found.emplace_back(i, j, k);
                if (alo < i && blo < j)
                    queue.emplace_back(alo, i, blo, j);
                if (i + k < ahi && j + k < bhi)
                    queue.emplace_back(i + k, ahi, j + k, bhi);
            }
        }
        std::sort(found.begin(), found.end());
        QList<Difflib::Block> out;
        int i1 = 0, j1 = 0, k1 = 0;
        for (const auto &[i2, j2, k2] : found) {
            if (i1 + k1 == i2 && j1 + k1 == j2) {
                k1 += k2;
            } else {
                if (k1)
                    out.append({i1, j1, k1});
                i1 = i2;
                j1 = j2;
                k1 = k2;
            }
        }
        if (k1)
            out.append({i1, j1, k1});
        return out;
    }

private:
    std::vector<int> m_a;
    std::vector<int> m_b;
    std::unordered_map<int, std::vector<int>> m_b2j;
};

std::vector<int> codePoints(const QString &s) {
    std::vector<int> out;
    for (char32_t c : s.toUcs4())
        out.push_back(int(c));
    return out;
}

} // namespace

namespace Difflib {

QList<Block> matchingBlocks(const QStringList &a, const QStringList &b) {
    QHash<QString, int> ids;
    auto intern = [&ids](const QStringList &list) {
        std::vector<int> out;
        out.reserve(size_t(list.size()));
        for (const QString &s : list) {
            auto it = ids.constFind(s);
            if (it == ids.constEnd())
                it = ids.insert(s, int(ids.size()));
            out.push_back(*it);
        }
        return out;
    };
    std::vector<int> ia = intern(a);
    std::vector<int> ib = intern(b);
    return Matcher(std::move(ia), std::move(ib), false).blocks();
}

double ratio(const QString &a, const QString &b) {
    std::vector<int> ca = codePoints(a), cb = codePoints(b);
    const size_t total = ca.size() + cb.size();
    if (!total)
        return 1.0;
    int matches = 0;
    for (const Block &blk : Matcher(std::move(ca), std::move(cb), true).blocks())
        matches += blk.size;
    return 2.0 * matches / double(total);
}

} // namespace Difflib
