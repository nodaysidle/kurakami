#include "songlist.h"

SongList::SongList(bool byNumber, std::function<Library::Query()> base, QObject *parent)
    : QAbstractListModel(parent), m_byNumber(byNumber), m_base(std::move(base)) {}

int SongList::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : count(); }

QHash<int, QByteArray> SongList::roleNames() const {
    return {{IdRole, "songId"}, {NumberRole, "number"}, {TitleRole, "title"}, {ArtistRole, "artist"}, {KindRole, "kind"},
            {LangRole, "lang"}, {CountryRole, "country"}, {LyricsRole, "lyrics"}, {PathRole, "path"}};
}

QVariant SongList::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= count())
        return {};
    const QVariantMap row = m_rows[index.row()].toMap();
    switch (role) {
    case IdRole: return row.value("id");
    case NumberRole: return row.value("number");
    case TitleRole: return row.value("title");
    case ArtistRole: return row.value("artist");
    case KindRole: return row.value("kind");
    case LangRole: return row.value("lang");
    case CountryRole: return row.value("country");
    case LyricsRole: return row.value("lyrics");
    case PathRole: return row.value("path");
    }
    return {};
}

Library::Query SongList::query(int offset) const {
    Library::Query q = m_base ? m_base() : Library::Query{};
    q.text = m_text;
    q.missing = m_missing;
    q.byNumber = m_byNumber;
    q.fromNumber = m_from;
    q.limit = PageSize;
    q.offset = offset;
    return q;
}

void SongList::setText(const QString &text) {
    if (text == m_text)
        return;
    m_text = text;
    emit filterChanged();
    reload();
}

void SongList::setMissing(bool missing) {
    if (missing == m_missing)
        return;
    m_missing = missing;
    emit filterChanged();
    reload();
}

void SongList::reload() {
    auto [rows, more] = Library::query(query(0));
    if (rows.isEmpty() && m_from) { // jumped past the last song: the book from the start again
        m_from.reset();
        emit filterChanged();
        std::tie(rows, more) = Library::query(query(0));
    }
    beginResetModel();
    m_rows = rows;
    m_more = more;
    endResetModel();
    emit countChanged();
}

void SongList::loadMore() {
    if (!m_more)
        return;
    const auto [rows, more] = Library::query(query(count()));
    m_more = more;
    if (!rows.isEmpty()) {
        beginInsertRows({}, count(), count() + int(rows.size()) - 1);
        m_rows += rows;
        endInsertRows();
    }
    emit countChanged();
}

QVariantMap SongList::at(int row) const { return row >= 0 && row < count() ? m_rows[row].toMap() : QVariantMap(); }

int SongList::rowOfNumber(qint64 number) const {
    for (int i = 0; i < count(); ++i)
        if (m_rows[i].toMap().value("number").toLongLong() == number)
            return i;
    return -1;
}

void SongList::startAt(qint64 number) {
    const std::optional<qint64> from = number < 0 ? std::nullopt : std::optional<qint64>(number);
    if (from == m_from && count())
        return;
    m_from = from;
    emit filterChanged();
    reload();
}

void SongList::refreshPath(const QString &path, const QString &status) {
    for (int i = 0; i < count(); ++i) {
        QVariantMap row = m_rows[i].toMap();
        if (row.value("path").toString() == path) {
            row.insert("lyrics", status);
            m_rows[i] = row;
            emit dataChanged(index(i), index(i), {LyricsRole});
        }
    }
}
