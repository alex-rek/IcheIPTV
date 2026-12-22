// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ChannelModel.h"
#include "core/Channel.h"

#include <QDateTime>
#include <QHash>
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
    Q_PROPERTY(QVariantList sources READ sources NOTIFY listChanged)
    Q_PROPERTY(QVariantList catalog READ catalog CONSTANT) // [{code, name, lists: [{name, url, epg, note, channels}]}]
    Q_PROPERTY(bool hasPin READ hasPin NOTIFY adultChanged)
    Q_PROPERTY(bool adultUnlocked READ adultUnlocked NOTIFY adultChanged)
    Q_PROPERTY(int visibleCount READ visibleCount NOTIFY groupsChanged) // in the list of all channels
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY groupsChanged) // adult channels of this playlist while locked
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
    int channelCount() const { return m_count; } // of the playlist itself, without the saved channels after it
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QString epgStatus() const { return m_epgStatus; }
    int epgRevision() const { return m_epgRevision; }

    // Return an error text, empty on success. id is empty for a new source.
    Q_INVOKABLE QString saveSource(const QString &id, const QString &name, const QString &location,
                                   const QString &epgUrl, const QString &userAgent);
    Q_INVOKABLE QString addFromCatalog(const QVariantMap &list, bool adult);
    Q_INVOKABLE void removeSource(const QString &id);
    Q_INVOKABLE void activateSource(const QString &id);
    Q_INVOKABLE void reload();
    Q_INVOKABLE static QString localPath(const QUrl &url) { return url.toLocalFile(); }

    // Adult content is hidden until the PIN is entered, and again after a restart. Texts are errors, empty on success.
    QVariantList catalog() const;
    bool hasPin() const { return !m_pinHash.isEmpty(); }
    bool adultUnlocked() const { return m_adultUnlocked; }
    int visibleCount() const;
    int hiddenCount() const { return m_adultUnlocked ? 0 : m_adultCount; }
    bool isLocked(int index) const { return !m_adultUnlocked && m_playlist.channels.at(index).adult; }
    Q_INVOKABLE QString createPin(const QString &pin); // the first one, or a new one while unlocked
    Q_INVOKABLE QString unlockAdult(const QString &pin);
    Q_INVOKABLE void lockAdult();
    Q_INVOKABLE void removePin(); // only while unlocked

    Q_INVOKABLE QVariantMap channel(int index) const;
    Q_INVOKABLE int indexByKey(const QString &key) const;
    Q_INVOKABLE void toggleFavorite(int index);
    Q_INVOKABLE void toggleHidden(int index);  // hidden channels are listed in the group "*hidden" only
    Q_INVOKABLE void toggleProxied(int index); // goes through the proxy when that is on for selected channels
    Q_INVOKABLE void markWatched(int index);
    Q_INVOKABLE QVariantList programmes(int index, double fromMs, double toMs) const;
    Q_INVOKABLE QVariantList upcoming(int index, int count) const; // the first one is on the air now, if known

    Q_INVOKABLE QVariant setting(const QString &key, const QVariant &fallback) const;
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);

    // The open playlist, then the saved channels that are not in it: favourites and the last watched one.
    const QList<Channel> &channelList() const { return m_playlist.channels; }
    QList<int> favoriteIndexes() const;
    bool isFavorite(int index) const;
    bool isHidden(int index) const { return isMarked(m_hidden, index); }
    bool isProxied(int index) const { return isMarked(m_proxied, index); }
    QList<int> recentIndexes() const;
    Programme nowPlaying(int index) const;

signals:
    void sourcesChanged(); // another playlist is active
    void listChanged();
    void adultChanged();
    void groupsChanged();
    void channelsLoaded();
    void statusChanged();
    void epgChanged();

private:
    struct Source
    {
        QString id, name, location, epgUrl, userAgent;
        bool adult = false; // the whole playlist
    };

    const Source *source(const QString &id) const;
    using Marks = QHash<QString, QSet<QString>>; // playlist id -> keys of its channels
    bool isMarked(const Marks &marks, int index) const;
    bool toggleMark(Marks &marks, const QString &name, int index);
    QString sourceOf(int index) const { return index < m_count ? m_active : m_playlist.channels.at(index).source; }
    QString uidOf(int index) const; // tells apart channels with one key in different playlists
    Channel snapshot(int index) const;
    void saveFavorites();
    void refreshSaved();
    void appendSaved();
    void convertFavorites(const QString &id, const QList<Channel> &channels);
    void convertOtherFavorites();
    QString firstSource() const; // that may be shown now
    QString addSource(Source src);
    void setAdultUnlocked(bool unlocked);
    void saveSources();
    void clearData();
    void loadPlaylist(bool force);
    void parsePlaylist(const QString &path, const QUrl &base, bool fresh, bool refreshFollows);
    void downloadPlaylist();
    void downloadRutube();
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
    int m_count = 0;
    int m_adultCount = 0;
    QByteArray m_pinSalt;
    QByteArray m_pinHash;
    int m_pinFailures = 0;
    qint64 m_pinBlockedUntil = 0;
    bool m_adultUnlocked = false;
    QList<Channel> m_favorites; // of all playlists, complete, so that they play whatever playlist is open
    QSet<QString> m_favoriteSet; // their uids
    Channel m_last;             // the last watched one; no address if there is none
    QStringList m_recent;
    Marks m_hidden;
    Marks m_proxied;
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
