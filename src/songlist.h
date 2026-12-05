#pragma once

#include <QAbstractListModel>
#include <functional>
#include <optional>

#include "library.h"

// A page-at-a-time view of the song book: the idle screen's book in number
// order, or the song book drawer's search. Queries are indexed and a page is
// 100 rows, so they run on the GUI thread.
class SongList : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY filterChanged)
    Q_PROPERTY(bool missing READ missing WRITE setMissing NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool more READ more NOTIFY countChanged)
    // Where the number-ordered book starts (a typed number past the loaded
    // stretch), or -1 for the beginning.
    Q_PROPERTY(qint64 from READ from NOTIFY filterChanged)

public:
    enum Role { IdRole = Qt::UserRole + 1, NumberRole, TitleRole, ArtistRole, KindRole, LangRole, CountryRole, LyricsRole, PathRole };
    static constexpr int PageSize = 100;

    // base gives the filters from the config (languages, countries, dedupe).
    SongList(bool byNumber, std::function<Library::Query()> base, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString text() const { return m_text; }
    void setText(const QString &text);
    bool missing() const { return m_missing; }
    void setMissing(bool missing);
    int count() const { return int(m_rows.size()); }
    bool more() const { return m_more; }
    qint64 from() const { return m_from.value_or(-1); }

    Q_INVOKABLE void reload();
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE QVariantMap at(int row) const;
    // The row showing song `number`, or -1 when it isn't loaded.
    Q_INVOKABLE int rowOfNumber(qint64 number) const;
    // Start the book at `number` (-1: the beginning). Past the last song, it
    // starts at the beginning again.
    Q_INVOKABLE void startAt(qint64 number);
    // The song's lyrics status changed (found, timed, synced): update its row.
    void refreshPath(const QString &path, const QString &status);

signals:
    void filterChanged();
    void countChanged();

private:
    Library::Query query(int offset) const;

    bool m_byNumber;
    std::function<Library::Query()> m_base;
    QString m_text;
    bool m_missing = false;
    std::optional<qint64> m_from;
    QVariantList m_rows;
    bool m_more = false;
};
