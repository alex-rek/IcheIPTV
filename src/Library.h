// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ChannelModel.h"
#include "core/Channel.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <functional>

// Playlists the user has added, the channels of the active one, its TV guide, favourites and history.
class Library : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QString activeSource READ activeSource NOTIFY sourcesChanged)
    Q_PROPERTY(ChannelModel *channels READ channels CONSTANT)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(int channelCount READ channelCount NOTIFY channelsLoaded)
    Q_PROPERTY(bool loading READ loading NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(QString epgStatus READ epgStatus NOTIFY statusChanged)
    Q_PROPERTY(int epgRevision READ epgRevision NOTIFY epgChanged)

public:
    explicit Library(QObject *parent = nullptr);

    static QString cacheDir();

    QVariantList sources() const;
    QString activeSource() const { return m_active; }
    ChannelModel *channels() const { return m_model; }
    QVariantList groups() const;
    int channelCount() const { return static_cast<int>(m_playlist.channels.size()); }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QString epgStatus() const { return m_epgStatus; }
    int epgRevision() const { return m_epgRevision; }

    // Return an error text, empty on success. id is empty for a new source.
    Q_INVOKABLE QString saveSource(const QString &id, const QString &name, const QString &location,
                                   const QString &epgUrl, const QString &userAgent);
    Q_INVOKABLE void removeSource(const QString &id);
    Q_INVOKABLE void activateSource(const QString &id);
    Q_INVOKABLE void reload();
    Q_INVOKABLE static QString localPath(const QUrl &url) { return url.toLocalFile(); }

    Q_INVOKABLE QVariantMap channel(int index) const;
    Q_INVOKABLE int indexByKey(const QString &key) const;
    Q_INVOKABLE void toggleFavorite(int index);
    Q_INVOKABLE void markWatched(int index);
    Q_INVOKABLE QVariantList programmes(int index, double fromMs, double toMs) const;
    Q_INVOKABLE QVariantList upcoming(int index, int count) const; // the first one is on the air now, if known

    Q_INVOKABLE QVariant setting(const QString &key, const QVariant &fallback) const;
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);

    const QList<Channel> &channelList() const { return m_playlist.channels; }
    bool isFavorite(int index) const;
    QList<int> recentIndexes() const;
    Programme nowPlaying(int index) const;

signals:
    void sourcesChanged();
    void groupsChanged();
    void channelsLoaded();
    void statusChanged();
    void epgChanged();

private:
    struct Source
    {
        QString id, name, location, epgUrl, userAgent;
    };

    const Source *source(const QString &id) const;
    void saveSources();
    void clearData();
    void loadPlaylist(bool force);
    void parsePlaylist(const QString &path, const QUrl &base, bool fresh, bool refreshFollows);
    void downloadPlaylist();
    void loadEpg(bool force);
    void fetchEpg(QStringList urls, QStringList files, bool force);
    void parseEpg(const QStringList &files);
    void download(const QUrl &url, const QString &path, const std::function<void(const QString &error)> &done);
    void setStatus(bool loading, const QString &error);
    void setEpgStatus(const QString &status);
    void tick();
    const QList<Programme> *guideOf(int index) const;

    QNetworkAccessManager m_net;
    QList<QPointer<QNetworkReply>> m_replies;
    ChannelModel *m_model;
    QTimer m_minute;

    QList<Source> m_sources;
    QString m_active;
    Playlist m_playlist;
    QStringList m_favorites;
    QSet<QString> m_favoriteSet;
    QStringList m_recent;
    EpgData m_epg;
    QStringList m_guideIds; // per channel: its id in m_epg, empty if the guide does not have it
    qint64 m_epgLoadedAt = 0;
    int m_epgRevision = 0;
    int m_generation = 0;    // bumped when the source changes: late results are dropped
    int m_epgGeneration = 0;
    bool m_loading = false;
    QString m_error;
    QString m_epgStatus;
};
