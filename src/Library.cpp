// SPDX-License-Identifier: GPL-3.0-or-later
#include "Library.h"
#include "core/M3uParser.h"
#include "core/XmltvParser.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrent>

#include <algorithm>
#include <memory>

namespace {

constexpr qint64 hourMs = 3600000;
constexpr qint64 playlistMaxAge = hourMs;
constexpr qint64 epgMaxAge = 12 * hourMs;
constexpr qint64 maxDownload = 1024LL * 1024 * 1024;
constexpr qint64 maxPlaylist = 256LL * 1024 * 1024;

QSettings openSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QCoreApplication::organizationName(),
                     QCoreApplication::applicationName());
}

qint64 fileAge(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() ? info.lastModified().msecsTo(QDateTime::currentDateTime()) : -1;
}

bool isWeb(const QString &location)
{
    return location.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || location.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
}

// Local path or web address typed by the user; an empty result means it is neither.
QString cleanLocation(const QString &text)
{
    QString s = text.trimmed();
    if (s.size() > 1 && s.startsWith(u'"') && s.endsWith(u'"')) // "Copy as path" in Explorer
        s = s.mid(1, s.size() - 2);
    if (s.isEmpty() || isWeb(s))
        return s;
    if (s.startsWith(QLatin1String("file:")))
        s = QUrl(s).toLocalFile();
    if (QFileInfo(s).isFile())
        return QFileInfo(s).absoluteFilePath();
    if (!s.contains(QLatin1String("://")) && !s.contains(u'\\') && s.section(u'/', 0, 0).contains(u'.'))
        return QStringLiteral("http://") + s;
    return {};
}

QString playlistCache(const QString &id)
{
    return Library::cacheDir() + QStringLiteral("/playlist-%1.m3u").arg(id);
}

QString epgCache(const QString &url)
{
    const QByteArray hash = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex();
    return Library::cacheDir() + QStringLiteral("/epg-%1.xml").arg(QString::fromLatin1(hash));
}

QVariantMap toMap(const Programme &p, qint64 shift)
{
    return {{QStringLiteral("start"), double(p.start + shift)},
            {QStringLiteral("stop"), double(p.stop + shift)},
            {QStringLiteral("title"), p.title},
            {QStringLiteral("description"), p.description}};
}

qint64 shiftOf(const Channel &ch)
{
    return qint64(ch.tvgShiftHours * hourMs);
}

} // namespace

QString Library::cacheDir()
{
    const QDir app(QCoreApplication::applicationDirPath());
    const QString dir = app.exists(QStringLiteral("portable.txt"))
        ? app.filePath(QStringLiteral("data/cache"))
        : QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    return dir;
}

Library::Library(QObject *parent) : QObject(parent), m_model(new ChannelModel(this))
{
    m_net.setTransferTimeout(30000);

    QSettings s = openSettings();
    const int n = s.beginReadArray(QStringLiteral("sources"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        m_sources.append({s.value("id").toString(), s.value("name").toString(), s.value("location").toString(),
                          s.value("epgUrl").toString(), s.value("userAgent").toString()});
    }
    s.endArray();

    // Guides of sources that are gone.
    const QFileInfoList old = QDir(cacheDir()).entryInfoList({QStringLiteral("epg-*")}, QDir::Files);
    for (const QFileInfo &f : old)
        if (fileAge(f.filePath()) > 14 * 24 * hourMs)
            QFile::remove(f.filePath());

    connect(&m_minute, &QTimer::timeout, this, &Library::tick);
    m_minute.start(60000);

    const QString active = s.value(QStringLiteral("active")).toString();
    if (source(active))
        activateSource(active);
    else if (!m_sources.isEmpty())
        activateSource(m_sources.first().id);
}

const Library::Source *Library::source(const QString &id) const
{
    for (const Source &src : m_sources)
        if (src.id == id)
            return &src;
    return nullptr;
}

QVariantList Library::sources() const
{
    QVariantList list;
    for (const Source &src : m_sources)
        list.append(QVariantMap{{"id", src.id}, {"name", src.name}, {"location", src.location},
                                {"epgUrl", src.epgUrl}, {"userAgent", src.userAgent}});
    return list;
}

void Library::saveSources()
{
    QSettings s = openSettings();
    s.remove(QStringLiteral("sources"));
    s.beginWriteArray(QStringLiteral("sources"), static_cast<int>(m_sources.size()));
    for (int i = 0; i < m_sources.size(); ++i) {
        const Source &src = m_sources[i];
        s.setArrayIndex(i);
        s.setValue("id", src.id);
        s.setValue("name", src.name);
        s.setValue("location", src.location);
        s.setValue("epgUrl", src.epgUrl);
        s.setValue("userAgent", src.userAgent);
    }
    s.endArray();
    s.setValue(QStringLiteral("active"), m_active);
    s.sync();
    // Playlist addresses usually contain the subscription's login.
    QFile::setPermissions(s.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

QString Library::saveSource(const QString &id, const QString &name, const QString &location, const QString &epgUrl,
                            const QString &userAgent)
{
    Source src;
    src.location = cleanLocation(location);
    if (src.location.isEmpty())
        return tr("Укажите ссылку http(s) или путь к файлу плейлиста");
    src.epgUrl = cleanLocation(epgUrl);
    if (src.epgUrl.isEmpty() && !epgUrl.trimmed().isEmpty())
        return tr("Адрес телепрограммы не похож на ссылку или файл");
    src.name = name.trimmed();
    if (src.name.isEmpty())
        src.name = isWeb(src.location) ? QUrl(src.location).host() : QFileInfo(src.location).completeBaseName();
    src.userAgent = userAgent.simplified();

    src.id = id;
    bool replaced = false;
    for (Source &existing : m_sources) {
        if (existing.id == id) {
            if (existing.location != src.location)
                QFile::remove(playlistCache(id));
            existing = src;
            replaced = true;
        }
    }
    if (!replaced) {
        src.id = QUuid::createUuid().toString(QUuid::Id128).left(12);
        m_sources.append(src);
    }
    activateSource(src.id);
    return {};
}

void Library::removeSource(const QString &id)
{
    m_sources.removeIf([&](const Source &src) { return src.id == id; });
    QFile::remove(playlistCache(id));
    QSettings s = openSettings();
    s.remove(QStringLiteral("favorites/") + id);
    s.remove(QStringLiteral("recent/") + id);
    if (id == m_active)
        activateSource(m_sources.isEmpty() ? QString() : m_sources.first().id);
    else
        saveSources();
    emit sourcesChanged();
}

void Library::activateSource(const QString &id)
{
    m_active = id;
    saveSources();
    clearData();
    const QSettings s = openSettings();
    m_favorites = s.value(QStringLiteral("favorites/") + id).toStringList();
    m_favoriteSet = QSet<QString>(m_favorites.cbegin(), m_favorites.cend());
    m_recent = s.value(QStringLiteral("recent/") + id).toStringList();
    emit sourcesChanged();
    if (source(id))
        loadPlaylist(false);
}

void Library::clearData()
{
    ++m_generation;
    ++m_epgGeneration;
    const auto replies = std::exchange(m_replies, {});
    for (const QPointer<QNetworkReply> &reply : replies)
        if (reply)
            reply->abort();
    m_playlist = Playlist();
    m_epg = EpgData();
    m_guideIds.clear();
    m_epgLoadedAt = 0;
    m_model->rebuild();
    setStatus(false, QString());
    setEpgStatus(QString());
    ++m_epgRevision;
    emit epgChanged();
    emit groupsChanged();
    emit channelsLoaded();
}

void Library::reload()
{
    if (source(m_active) && !m_loading)
        loadPlaylist(true);
}

void Library::setStatus(bool loading, const QString &error)
{
    m_loading = loading;
    m_error = error;
    emit statusChanged();
}

void Library::setEpgStatus(const QString &status)
{
    m_epgStatus = status;
    emit statusChanged();
}

void Library::download(const QUrl &url, const QString &path, const std::function<void(const QString &)> &done)
{
    QNetworkRequest request(url);
    const Source *src = source(m_active);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      src && !src->userAgent.isEmpty() ? src->userAgent : QStringLiteral("IcheIPTV/" ICHEIPTV_VERSION));
    // Guides compress very well, which trips Qt's archive bomb check; the size limit below does that job.
    request.setDecompressedSafetyCheckThreshold(-1);
    auto file = std::make_shared<QSaveFile>(path);
    if (!file->open(QIODevice::WriteOnly)) {
        done(tr("не удаётся записать файл в кэш"));
        return;
    }
    QNetworkReply *reply = m_net.get(request);
    m_replies.append(reply);
    auto failure = std::make_shared<QString>();
    connect(reply, &QNetworkReply::readyRead, this, [reply, file, failure]() {
        if (!failure->isEmpty())
            return;
        const QByteArray data = reply->readAll();
        if (file->pos() + data.size() > maxDownload)
            *failure = tr("файл слишком большой");
        else if (file->write(data) != data.size())
            *failure = tr("не хватает места на диске");
        if (!failure->isEmpty())
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, failure, done]() {
        m_replies.removeAll(reply);
        reply->deleteLater();
        QString error = *failure;
        if (error.isEmpty() && reply->error() != QNetworkReply::NoError) {
            // Qt's own message contains the full address, and with it the subscription's login.
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (http >= 400)
                error = tr("сервер ответил ошибкой %1").arg(http);
            else if (reply->error() == QNetworkReply::HostNotFoundError)
                error = tr("сервер не найден");
            else if (reply->error() == QNetworkReply::SslHandshakeFailedError)
                error = tr("ошибка защищённого соединения");
            else
                error = tr("нет связи с сервером");
        }
        if (error.isEmpty() && !file->commit())
            error = tr("не удаётся записать файл в кэш");
        done(error);
    });
}

void Library::loadPlaylist(bool force)
{
    const Source src = *source(m_active);
    setStatus(true, QString());
    if (!isWeb(src.location)) {
        parsePlaylist(src.location, QUrl::fromLocalFile(src.location), force, false);
        return;
    }
    const QString cache = playlistCache(src.id);
    const qint64 age = fileAge(cache);
    const bool refresh = force || age < 0 || age > playlistMaxAge;
    if (age >= 0 && m_playlist.channels.isEmpty())
        parsePlaylist(cache, QUrl(src.location), false, refresh);
    if (refresh)
        downloadPlaylist();
}

void Library::downloadPlaylist()
{
    const Source src = *source(m_active);
    const int generation = m_generation;
    const QString incoming = playlistCache(src.id) + QStringLiteral(".new");
    download(QUrl(src.location), incoming, [this, generation, src, incoming](const QString &error) {
        if (generation != m_generation)
            return;
        if (error.isEmpty()) {
            parsePlaylist(incoming, QUrl(src.location), true, false);
            return;
        }
        // An older copy may still be in use, so say what happened and carry on with the guide.
        setStatus(false, tr("Плейлист не обновлён: %1").arg(error));
        loadEpg(false);
    });
}

void Library::parsePlaylist(const QString &path, const QUrl &base, bool fresh, bool refreshFollows)
{
    const int generation = m_generation;
    QtConcurrent::run([path, base]() {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > maxPlaylist)
            return Playlist();
        return parseM3u(file.readAll(), base);
    }).then(this, [this, generation, path, fresh, refreshFollows](const Playlist &playlist) {
        const bool downloaded = path.endsWith(QLatin1String(".m3u.new"));
        if (generation != m_generation) {
            if (downloaded)
                QFile::remove(path);
            return;
        }
        if (playlist.channels.isEmpty()) {
            if (downloaded)
                QFile::remove(path);
            if (!refreshFollows)
                setStatus(false, tr("В плейлисте не найдено ни одного канала"));
            return;
        }
        if (downloaded) { // proved to be good: it replaces the previous copy
            const QString cache = path.chopped(4);
            QFile::remove(cache);
            QFile::rename(path, cache);
        }
        m_playlist = playlist;
        m_guideIds.clear();
        m_model->rebuild();
        emit groupsChanged();
        emit channelsLoaded();
        if (!refreshFollows) {
            setStatus(false, QString());
            loadEpg(fresh);
        }
    });
}

void Library::loadEpg(bool force)
{
    const Source *src = source(m_active);
    if (!src || m_playlist.channels.isEmpty())
        return;
    ++m_epgGeneration;
    m_epgLoadedAt = QDateTime::currentMSecsSinceEpoch(); // also after a failure: try again in some hours, not every minute
    const QStringList urls = src->epgUrl.isEmpty() ? m_playlist.epgUrls.mid(0, 3) : QStringList{src->epgUrl};
    if (urls.isEmpty()) {
        setEpgStatus(tr("В плейлисте нет ссылки на телепрограмму"));
        return;
    }
    setEpgStatus(tr("Загружается телепрограмма…"));
    fetchEpg(urls, {}, force);
}

// Goes through the addresses one by one, collecting local files, then parses them together.
void Library::fetchEpg(QStringList urls, QStringList files, bool force)
{
    while (!urls.isEmpty()) {
        const QString url = urls.takeFirst();
        if (!isWeb(url)) {
            files.append(url);
            continue;
        }
        const QString cache = epgCache(url);
        const qint64 age = fileAge(cache);
        // Even a forced refresh does not fetch a guide twice within half an hour: they are large.
        if (age >= 0 && age < (force ? hourMs / 2 : epgMaxAge)) {
            files.append(cache);
            continue;
        }
        const int generation = m_epgGeneration;
        download(QUrl(url), cache, [=, this](const QString &error) {
            if (generation != m_epgGeneration)
                return;
            QStringList next = files;
            if (error.isEmpty() || QFile::exists(cache))
                next.append(cache);
            if (next.isEmpty() && urls.isEmpty())
                setEpgStatus(tr("Телепрограмма не загружена: %1").arg(error));
            else
                fetchEpg(urls, next, force);
        });
        return;
    }
    if (!files.isEmpty())
        parseEpg(files);
}

void Library::parseEpg(const QStringList &files)
{
    struct Result
    {
        EpgData data;
        QStringList ids;
        QString error;
        int matched = 0;
    };
    const int generation = m_epgGeneration;
    const QList<Channel> channels = m_playlist.channels;
    QtConcurrent::run([files, channels]() {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        Result result;
        for (const QString &path : files) {
            // Margins on both sides leave room for tvg-shift.
            XmltvParser parser(channels, now - 24 * hourMs, now + 5 * 24 * hourMs);
            const QString error = readXmltvFile(path, parser);
            if (!error.isEmpty()) {
                result.error = error;
                if (path.startsWith(cacheDir()))
                    QFile::remove(path); // do not keep an error page for half a day
                continue;
            }
            EpgData data = parser.finish();
            for (auto it = data.programmes.begin(); it != data.programmes.end(); ++it)
                if (!result.data.programmes.contains(it.key()))
                    result.data.programmes.insert(it.key(), it.value());
            for (auto it = data.idByName.cbegin(); it != data.idByName.cend(); ++it)
                if (!result.data.idByName.contains(it.key()) && data.programmes.contains(it.value()))
                    result.data.idByName.insert(it.key(), it.value());
        }
        result.ids.reserve(channels.size());
        for (const Channel &ch : channels) {
            QString id = ch.tvgId.toLower();
            // iptv-org adds the feed to the id ("Channel.ru@HD"); guides often list the channel only.
            if (!result.data.programmes.contains(id) && id.contains(u'@'))
                id = id.section(u'@', 0, 0);
            if (id.isEmpty() || !result.data.programmes.contains(id)) {
                id = result.data.idByName.value(normaliseChannelName(ch.name));
                if (id.isEmpty() && !ch.tvgName.isEmpty())
                    id = result.data.idByName.value(normaliseChannelName(ch.tvgName));
            }
            result.matched += id.isEmpty() ? 0 : 1;
            result.ids.append(id);
        }
        return result;
    }).then(this, [this, generation](const Result &result) {
        if (generation != m_epgGeneration)
            return;
        if (result.data.programmes.isEmpty()) {
            setEpgStatus(result.error.isEmpty() ? tr("В телепрограмме нет каналов из этого плейлиста")
                                                : tr("Телепрограмма не загружена: %1").arg(result.error));
            return;
        }
        m_epg = result.data;
        m_guideIds = result.ids;
        setEpgStatus(tr("Телепрограмма есть для %1 из %2 каналов").arg(result.matched).arg(m_guideIds.size()));
        ++m_epgRevision;
        emit epgChanged();
        m_model->refreshProgrammes();
    });
}

void Library::tick()
{
    if (m_epgLoadedAt && !m_loading && QDateTime::currentMSecsSinceEpoch() - m_epgLoadedAt > epgMaxAge)
        loadEpg(false);
    ++m_epgRevision;
    emit epgChanged();
    m_model->refreshProgrammes();
}

QVariantList Library::groups() const
{
    QHash<QString, int> counts;
    for (const Channel &ch : m_playlist.channels)
        for (const QString &group : ch.groups)
            ++counts[group];
    QVariantList list{QVariantMap{{"id", ""}, {"name", tr("Все каналы")}, {"count", channelCount()}},
                      QVariantMap{{"id", "*fav"}, {"name", tr("Избранное")}, {"count", -1}},
                      QVariantMap{{"id", "*recent"}, {"name", tr("Недавние")}, {"count", -1}}};
    for (const QString &group : m_playlist.groups)
        list.append(QVariantMap{{"id", group}, {"name", group}, {"count", counts.value(group)}});
    return list;
}

QVariantMap Library::channel(int index) const
{
    if (index < 0 || index >= m_playlist.channels.size())
        return {};
    const Channel &ch = m_playlist.channels[index];
    const Source *src = source(m_active);
    return {{"index", index},
            {"key", ch.key()},
            {"number", index + 1},
            {"name", ch.name},
            {"logo", ch.logo},
            {"group", ch.group},
            {"url", ch.url},
            {"userAgent", ch.userAgent.isEmpty() && src ? src->userAgent : ch.userAgent},
            {"referrer", ch.referrer},
            {"favorite", isFavorite(index)}};
}

int Library::indexByKey(const QString &key) const
{
    for (int i = 0; i < m_playlist.channels.size(); ++i)
        if (m_playlist.channels[i].key() == key)
            return i;
    return -1;
}

bool Library::isFavorite(int index) const
{
    return !m_favoriteSet.isEmpty() && m_favoriteSet.contains(m_playlist.channels.at(index).key());
}

void Library::toggleFavorite(int index)
{
    if (index < 0 || index >= m_playlist.channels.size())
        return;
    const QString key = m_playlist.channels[index].key();
    if (m_favoriteSet.remove(key)) {
        m_favorites.removeAll(key);
    } else {
        m_favoriteSet.insert(key);
        m_favorites.append(key);
    }
    openSettings().setValue(QStringLiteral("favorites/") + m_active, m_favorites);
    if (m_model->group() == QLatin1String("*fav"))
        m_model->rebuild();
    else
        m_model->refreshChannel(index);
}

void Library::markWatched(int index)
{
    if (index < 0 || index >= m_playlist.channels.size())
        return;
    const QString key = m_playlist.channels[index].key();
    m_recent.removeAll(key);
    m_recent.prepend(key);
    m_recent = m_recent.mid(0, 30);
    openSettings().setValue(QStringLiteral("recent/") + m_active, m_recent);
}

QList<int> Library::recentIndexes() const
{
    QHash<QString, int> byKey;
    for (int i = static_cast<int>(m_playlist.channels.size()) - 1; i >= 0; --i)
        byKey.insert(m_playlist.channels[i].key(), i);
    QList<int> list;
    for (const QString &key : m_recent)
        if (const auto it = byKey.constFind(key); it != byKey.cend())
            list.append(*it);
    return list;
}

const QList<Programme> *Library::guideOf(int index) const
{
    if (index < 0 || index >= m_guideIds.size() || m_guideIds[index].isEmpty())
        return nullptr;
    const auto it = m_epg.programmes.constFind(m_guideIds[index]);
    return it == m_epg.programmes.cend() ? nullptr : &*it;
}

Programme Library::nowPlaying(int index) const
{
    const QList<Programme> *guide = guideOf(index);
    if (!guide)
        return {};
    const qint64 shift = shiftOf(m_playlist.channels[index]);
    const qint64 now = QDateTime::currentMSecsSinceEpoch() - shift;
    auto it = std::upper_bound(guide->cbegin(), guide->cend(), now, [](qint64 t, const Programme &p) { return t < p.start; });
    if (it == guide->cbegin() || (--it)->stop <= now)
        return {};
    Programme p = *it;
    p.start += shift;
    p.stop += shift;
    return p;
}

QVariantList Library::programmes(int index, double fromMs, double toMs) const
{
    QVariantList list;
    if (const QList<Programme> *guide = guideOf(index)) {
        const qint64 shift = shiftOf(m_playlist.channels[index]);
        for (const Programme &p : *guide)
            if (p.stop + shift > fromMs && p.start + shift < toMs)
                list.append(toMap(p, shift));
    }
    return list;
}

QVariantList Library::upcoming(int index, int count) const
{
    QVariantList list;
    if (const QList<Programme> *guide = guideOf(index)) {
        const qint64 shift = shiftOf(m_playlist.channels[index]);
        const qint64 now = QDateTime::currentMSecsSinceEpoch() - shift;
        for (const Programme &p : *guide) {
            if (p.stop <= now)
                continue;
            list.append(toMap(p, shift));
            if (list.size() >= count)
                break;
        }
    }
    return list;
}

QVariant Library::setting(const QString &key, const QVariant &fallback) const
{
    return openSettings().value(QStringLiteral("ui/") + key, fallback);
}

void Library::setSetting(const QString &key, const QVariant &value)
{
    openSettings().setValue(QStringLiteral("ui/") + key, value);
}
