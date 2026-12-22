// SPDX-License-Identifier: GPL-3.0-or-later
#include "ChannelModel.h"
#include "Library.h"

ChannelModel::ChannelModel(Library *library) : QAbstractListModel(library), m_library(library) {}

int ChannelModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> ChannelModel::roleNames() const
{
    return {{IndexRole, "channelIndex"}, {NameRole, "name"},         {LogoRole, "logo"},
            {NumberRole, "number"},      {FavoriteRole, "favorite"}, {NowTitleRole, "nowTitle"},
            {NowProgressRole, "nowProgress"}, {ProxiedRole, "proxied"}};
}

QVariant ChannelModel::data(const QModelIndex &modelIndex, int role) const
{
    const int index = m_rows.value(modelIndex.row(), -1);
    if (index < 0 || index >= m_library->channelList().size())
        return {};
    const Channel &ch = m_library->channelList().at(index);
    switch (role) {
    case IndexRole:
        return index;
    case NameRole:
        return ch.name;
    case LogoRole:
        return ch.logo;
    case NumberRole:
        return index < m_library->channelCount() ? index + 1 : 0; // no number for a favourite from another playlist
    case FavoriteRole:
        return m_library->isFavorite(index);
    case ProxiedRole:
        return m_library->isProxied(index);
    case NowTitleRole:
        return m_library->nowPlaying(index).title;
    case NowProgressRole: {
        const Programme p = m_library->nowPlaying(index);
        return p.stop > p.start ? double(QDateTime::currentMSecsSinceEpoch() - p.start) / double(p.stop - p.start) : 0.0;
    }
    default:
        return {};
    }
}

void ChannelModel::setGroup(const QString &group)
{
    if (group == m_group)
        return;
    m_group = group;
    rebuild();
    emit filterChanged();
}

void ChannelModel::setSearch(const QString &search)
{
    if (search == m_search)
        return;
    m_search = search;
    rebuild();
    emit filterChanged();
}

void ChannelModel::rebuild()
{
    beginResetModel();
    m_rows.clear();
    const QList<Channel> &all = m_library->channelList();
    const QString needle = m_search.trimmed();
    if (!needle.isEmpty()) {
        // A search always covers the whole playlist, whatever group is open.
        for (int i = 0; i < m_library->channelCount(); ++i)
            if (!m_library->isLocked(i) && !m_library->isHidden(i) && all[i].name.contains(needle, Qt::CaseInsensitive))
                m_rows.append(i);
    } else if (m_group == QLatin1String("*recent")) {
        m_rows = m_library->recentIndexes();
    } else if (m_group == QLatin1String("*fav")) {
        m_rows = m_library->favoriteIndexes();
    } else {
        const bool hidden = m_group == QLatin1String("*hidden");
        for (int i = 0; i < m_library->channelCount(); ++i)
            if (!m_library->isLocked(i) && m_library->isHidden(i) == hidden
                && (hidden || m_group.isEmpty() || all[i].groups.contains(m_group)))
                m_rows.append(i);
    }
    endResetModel();
    emit countChanged();
}

void ChannelModel::refreshProgrammes()
{
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(count() - 1), {NowTitleRole, NowProgressRole});
}

void ChannelModel::refreshChannel(int channelIndex)
{
    const int row = rowOf(channelIndex);
    if (row >= 0)
        emit dataChanged(index(row), index(row));
}
