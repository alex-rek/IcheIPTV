// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

class Library;

// The channels of the active source, narrowed by group and search text. Favourites are those of all sources.
// "index" in QML-facing calls is the channel's place in the playlist, "row" its place in this filtered view.
class ChannelModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Library")
    Q_PROPERTY(QString group READ group WRITE setGroup NOTIFY filterChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { IndexRole = Qt::UserRole + 1, NameRole, LogoRole, NumberRole, FavoriteRole, NowTitleRole, NowProgressRole, ProxiedRole };

    explicit ChannelModel(Library *library);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // "" = all, "*fav" = favourites, "*recent" = recently watched, "*hidden" = hidden by the user, anything else = playlist group
    QString group() const { return m_group; }
    void setGroup(const QString &group);
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    int count() const { return static_cast<int>(m_rows.size()); }

    Q_INVOKABLE int indexAt(int row) const { return m_rows.value(row, -1); }
    Q_INVOKABLE int rowOf(int index) const { return static_cast<int>(m_rows.indexOf(index)); }

    void rebuild();
    void refreshProgrammes();
    void refreshChannel(int index);

signals:
    void filterChanged();
    void countChanged();

private:
    Library *m_library;
    QList<int> m_rows;
    QString m_group;
    QString m_search;
};
