// SPDX-License-Identifier: GPL-3.0-or-later
#include "Library.h"
#include "Settings.h"
#include "core/M3uParser.h"
#include "core/RutubeTv.h"
#include "core/StreamPage.h"
#include "core/XmltvParser.h"

#include <QMap>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QSaveFile>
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

// A playlist that comes with the program: "builtin:name.m3u".
QString builtinPath(const QString &location)
{
    return location.startsWith(QLatin1String("builtin:")) && !location.contains(u'/')
        ? QStringLiteral(":/qt/qml/IcheIPTV/catalog/") + location.mid(8) : QString();
}

QByteArray pinHash(const QString &pin, const QByteArray &salt)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, pin.toUtf8(), salt, 100000, 32).toHex();
}

// Local path or web address typed by the user; an empty result means it is neither.
QString cleanLocation(const QString &text)
{
    QString s = text.trimmed();
    if (s.size() > 1 && s.startsWith(u'"') && s.endsWith(u'"')) // "Copy as path" in Explorer
        s = s.mid(1, s.size() - 2);
    if (s.isEmpty() || isWeb(s) || s == rutubeLocation() || QFile::exists(builtinPath(s)))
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

QString rutubeGuide()
{
    return Library::cacheDir() + QStringLiteral("/rutube-guide.xml");
}

QVariantMap toMap(const Programme &p, qint64 shift)
{
    return {{QStringLiteral("start"), double(p.start + shift)},
            {QStringLiteral("stop"), double(p.stop + shift)},
            {QStringLiteral("title"), p.title},
            {QStringLiteral("description"), p.description}};
}

QString uidOf(const Channel &ch)
{
    return ch.source + u'|' + ch.key();
}

QString toJson(const Channel &ch)
{
    QJsonObject o{{"source", ch.source}, {"name", ch.name}, {"url", ch.url}};
    const auto add = [&o](const char *key, const QString &value) {
        if (!value.isEmpty())
            o.insert(QLatin1String(key), value);
    };
    add("logo", ch.logo);
    add("group", ch.group);
    add("tvgId", ch.tvgId);
    add("tvgName", ch.tvgName);
    add("userAgent", ch.userAgent);
    add("referrer", ch.referrer);
    if (ch.tvgShiftHours != 0)
        o.insert(QStringLiteral("shift"), ch.tvgShiftHours);
    if (ch.adult)
        o.insert(QStringLiteral("adult"), true);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

Channel fromJson(const QString &text)
{
    const QJsonObject o = QJsonDocument::fromJson(text.toUtf8()).object();
    const auto get = [&o](const char *key) { return o.value(QLatin1String(key)).toString(); };
    Channel ch;
    ch.source = get("source");
    ch.name = get("name");
    ch.url = get("url");
    ch.logo = get("logo");
    ch.group = get("group");
    ch.tvgId = get("tvgId");
    ch.tvgName = get("tvgName");
    ch.userAgent = get("userAgent");
    ch.referrer = get("referrer");
    ch.tvgShiftHours = o.value(QLatin1String("shift")).toDouble();
    ch.adult = o.value(QLatin1String("adult")).toBool();
    return ch;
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
                          s.value("epgUrl").toString(), s.value("userAgent").toString(), s.value("adult").toBool()});
    }
    s.endArray();

    m_pinSalt = QByteArray::fromHex(s.value(QStringLiteral("adult/salt")).toByteArray());
    m_pinHash = s.value(QStringLiteral("adult/hash")).toByteArray();
    m_pinFailures = s.value(QStringLiteral("adult/failures")).toInt();
    m_pinBlockedUntil = s.value(QStringLiteral("adult/blockedUntil")).toLongLong();
    connect(this, &Library::sourcesChanged, this, &Library::listChanged);

    const QStringList favorites = s.value(QStringLiteral("favoriteChannels")).toStringList();
    for (const QString &text : favorites) {
        const Channel ch = fromJson(text);
        if (!ch.url.isEmpty() && !m_favoriteSet.contains(::uidOf(ch))) {
            m_favorites.append(ch);
            m_favoriteSet.insert(::uidOf(ch));
        }
    }
    m_last = fromJson(s.value(QStringLiteral("lastChannel")).toString());
    for (auto [name, marks] : {std::pair("hidden", &m_hidden), std::pair("proxied", &m_proxied)}) {
        s.beginGroup(QLatin1String(name));
        const QStringList ids = s.childKeys();
        for (const QString &id : ids) {
            const QStringList keys = s.value(id).toStringList();
            marks->insert(id, QSet<QString>(keys.cbegin(), keys.cend()));
        }
        s.endGroup();
    }

    // Guides of sources that are gone.
    const QFileInfoList old = QDir(cacheDir()).entryInfoList({QStringLiteral("epg-*")}, QDir::Files);
    for (const QFileInfo &f : old)
        if (fileAge(f.filePath()) > 14 * 24 * hourMs)
            QFile::remove(f.filePath());

    connect(&m_minute, &QTimer::timeout, this, &Library::tick);
    m_minute.start(60000);

    const QString active = s.value(QStringLiteral("active")).toString();
    const Source *last = source(active);
    if (last && !last->adult)
        activateSource(active);
    else if (!firstSource().isEmpty())
        activateSource(firstSource());
    else
        clearData(); // the saved channels are there without any playlist
    convertOtherFavorites();
}

const Library::Source *Library::source(const QString &id) const
{
    for (const Source &src : m_sources)
        if (src.id == id)
            return &src;
    return nullptr;
}

QString Library::firstSource() const
{
    for (const Source &src : m_sources)
        if (m_adultUnlocked || !src.adult)
            return src.id;
    return {};
}

QVariantList Library::catalog() const
{
    QFile file(QStringLiteral(":/qt/qml/IcheIPTV/catalog/catalog.json"));
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).array().toVariantList() : QVariantList();
}

QVariantList Library::sources() const
{
    QVariantList list;
    for (const Source &src : m_sources)
        if (m_adultUnlocked || !src.adult)
            list.append(QVariantMap{{"id", src.id}, {"name", src.name}, {"location", src.location},
                                {"epgUrl", src.epgUrl}, {"userAgent", src.userAgent},
                                {"adult", src.adult}});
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
        s.setValue("adult", src.adult);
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
        src.name = vkLiveChannel(QUrl(src.location));
    if (src.name.isEmpty())
        src.name = isWeb(src.location) ? QUrl(src.location).host() : QFileInfo(src.location).completeBaseName();
    src.userAgent = userAgent.simplified();

    src.id = id;
    return addSource(src);
}

QString Library::addFromCatalog(const QVariantMap &list, bool adult)
{
    if (adult && !m_adultUnlocked)
        return tr("Сначала введите PIN-код");
    Source src;
    src.name = list.value(QStringLiteral("name")).toString();
    src.location = list.value(QStringLiteral("url")).toString();
    src.epgUrl = list.value(QStringLiteral("epg")).toString();
    src.adult = adult;
    for (const Source &existing : std::as_const(m_sources))
        if (existing.location == src.location) { // already there: just open it
            activateSource(existing.id);
            return {};
        }
    return addSource(src);
}

QString Library::addSource(Source src)
{
    const QString id = src.id;
    bool replaced = false;
    for (Source &existing : m_sources) {
        if (existing.id == id) {
            if (existing.location != src.location)
                QFile::remove(playlistCache(id));
            src.adult = existing.adult;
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
    s.remove(QStringLiteral("favorites/") + id); // the format before 0.3
    s.remove(QStringLiteral("recent/") + id);
    s.remove(QStringLiteral("hidden/") + id);
    m_hidden.remove(id);
    // Favourites stay, and so does their way through the proxy.
    if (std::none_of(m_favorites.cbegin(), m_favorites.cend(), [&](const Channel &ch) { return ch.source == id; })) {
        s.remove(QStringLiteral("proxied/") + id);
        m_proxied.remove(id);
    }
    if (m_last.source == id) {
        m_last = Channel();
        s.remove(QStringLiteral("lastChannel"));
    }
    if (id == m_active)
        activateSource(firstSource());
    else
        saveSources();
    emit sourcesChanged();
}

QString Library::createPin(const QString &pin)
{
    if (hasPin() && !m_adultUnlocked)
        return tr("Сначала введите нынешний PIN-код");
    if (pin.size() != 4)
        return tr("PIN-код состоит из 4 цифр");
    quint32 random[4];
    QRandomGenerator::system()->fillRange(random);
    m_pinSalt = QByteArray(reinterpret_cast<const char *>(random), sizeof random);
    m_pinHash = pinHash(pin, m_pinSalt);
    QSettings s = openSettings();
    s.setValue(QStringLiteral("adult/salt"), QString::fromLatin1(m_pinSalt.toHex()));
    s.setValue(QStringLiteral("adult/hash"), QString::fromLatin1(m_pinHash));
    setAdultUnlocked(true);
    return {};
}

QString Library::unlockAdult(const QString &pin)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_pinBlockedUntil > now)
        return tr("Слишком много попыток. Подождите %1 с").arg((qMin(m_pinBlockedUntil - now, qint64(60000)) + 999) / 1000);
    const bool right = hasPin() && pinHash(pin, m_pinSalt) == m_pinHash;
    m_pinFailures = right ? 0 : m_pinFailures + 1;
    if (m_pinFailures >= 5) {
        m_pinFailures = 0;
        m_pinBlockedUntil = now + 60000;
    }
    QSettings s = openSettings();
    s.setValue(QStringLiteral("adult/failures"), m_pinFailures);
    s.setValue(QStringLiteral("adult/blockedUntil"), m_pinBlockedUntil);
    if (!right)
        return tr("Неверный PIN-код");
    setAdultUnlocked(true);
    return {};
}

void Library::lockAdult()
{
    setAdultUnlocked(false);
}

void Library::removePin()
{
    if (!m_adultUnlocked)
        return;
    m_pinHash.clear();
    m_pinSalt.clear();
    openSettings().remove(QStringLiteral("adult"));
    setAdultUnlocked(false);
}

void Library::setAdultUnlocked(bool unlocked)
{
    m_adultUnlocked = unlocked;
    const Source *src = source(m_active);
    if (!unlocked && src && src->adult) {
        activateSource(firstSource());
    } else {
        m_model->rebuild();
        emit groupsChanged();
        emit listChanged();
        if (m_active.isEmpty() && !firstSource().isEmpty())
            activateSource(firstSource());
    }
    emit adultChanged();
}

void Library::activateSource(const QString &id)
{
    if (const Source *src = source(id); src && src->adult && !m_adultUnlocked)
        return;
    m_active = id;
    saveSources();
    clearData();
    m_recent = openSettings().value(QStringLiteral("recent/") + id).toStringList();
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
    m_count = 0;
    m_adultCount = 0;
    appendSaved();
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
            if (http == 407)
                error = tr("прокси-сервер не принял логин или пароль");
            else if (http >= 400)
                error = tr("сервер ответил ошибкой %1").arg(http);
            else if (reply->error() >= QNetworkReply::ProxyConnectionRefusedError
                     && reply->error() <= QNetworkReply::UnknownProxyError)
                error = tr("прокси-сервер не пропустил соединение");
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
    const bool rutube = src.location == rutubeLocation();
    if (!isWeb(src.location) && !rutube) {
        const QString builtin = builtinPath(src.location);
        if (builtin.isEmpty())
            parsePlaylist(src.location, QUrl::fromLocalFile(src.location), force, false);
        else
            parsePlaylist(builtin, QUrl(), force, false);
        return;
    }
    const QString cache = playlistCache(src.id);
    if (!pageStreamRequest(QUrl(src.location)).isEmpty()) { // a single channel instead of a playlist
        const QString incoming = cache + QStringLiteral(".new");
        QSaveFile file(incoming);
        const QByteArray list = "#EXTM3U\n#EXTINF:-1," + src.name.simplified().toUtf8() + '\n' + src.location.toUtf8() + '\n';
        if (file.open(QIODevice::WriteOnly) && file.write(list) == list.size() && file.commit())
            parsePlaylist(incoming, QUrl(), force, false);
        else
            setStatus(false, tr("Плейлист не обновлён: %1").arg(tr("не удаётся записать файл в кэш")));
        return;
    }
    const qint64 age = fileAge(cache);
    const bool refresh = force || age < 0 || age > playlistMaxAge;
    if (age >= 0 && !m_count)
        parsePlaylist(cache, QUrl(src.location), false, refresh);
    if (refresh && rutube)
        downloadRutube();
    else if (refresh)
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

// The list of channels and the list with programmes, some pages each. The site takes seconds for a page, so the
// usual number of them is asked for at once; a page after the last one is an error and does not matter.
void Library::downloadRutube()
{
    struct Job
    {
        QMap<int, QByteArray> pages[2];
        QString error;
        int running = 0;
        int asked = 3;
    };
    const auto job = std::make_shared<Job>();
    const int generation = m_generation;
    const QString incoming = playlistCache(m_active) + QStringLiteral(".new");
    const auto fetch = std::make_shared<std::function<void(int, int)>>();
    const auto check = [this, job, incoming](const std::function<void(int, int)> &fetch) {
        QList<QByteArray> pages[2];
        bool complete = true;
        for (int kind = 0; kind < 2; ++kind) {
            for (int page = 1; page <= job->asked; ++page) {
                const QByteArray data = job->pages[kind].value(page);
                complete = complete && !data.isEmpty(); // half of a list would throw channels out
                pages[kind].append(data);
                if (!rutubeHasMore(data))
                    break;
            }
        }
        if (complete && job->asked < 10 && (rutubeHasMore(pages[0].last()) || rutubeHasMore(pages[1].last()))) {
            ++job->asked;
            job->running = 2;
            fetch(0, job->asked);
            fetch(1, job->asked);
            return;
        }
        const auto write = [](const QString &path, const QByteArray &data) {
            QSaveFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
        };
        QString error;
        const RutubeTv tv = complete ? makeRutubeTv(pages[0], pages[1]) : RutubeTv();
        if (tv.playlist.isEmpty())
            error = !complete && !job->error.isEmpty() ? job->error : tr("RUTUBE не прислал список каналов");
        else if (!write(rutubeGuide(), tv.guide) || !write(incoming, tv.playlist))
            error = tr("не удаётся записать файл в кэш");
        if (!error.isEmpty()) {
            setStatus(false, tr("Плейлист не обновлён: %1").arg(error));
            loadEpg(false);
            return;
        }
        parsePlaylist(incoming, QUrl(), true, false);
    };
    // Weak, because the function would otherwise own itself.
    *fetch = [this, job, generation, check, self = std::weak_ptr(fetch)](int kind, int page) {
        const QString path = cacheDir() + QStringLiteral("/rutube-%1-%2.json").arg(kind).arg(page);
        download(rutubeListPage(page, kind == 1), path, [this, job, generation, check, kind, page, path, fetch = self.lock()](const QString &error) {
            if (QFile file(path); error.isEmpty() && file.open(QIODevice::ReadOnly))
                job->pages[kind].insert(page, file.readAll());
            QFile::remove(path);
            if (generation != m_generation)
                return;
            if (!error.isEmpty() && (job->error.isEmpty() || page == 1))
                job->error = error;
            if (--job->running == 0)
                check(*fetch);
        });
    };
    job->running = 2 * job->asked;
    for (int page = 1, last = job->asked; page <= last; ++page) {
        (*fetch)(0, page);
        (*fetch)(1, page);
    }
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
        m_count = static_cast<int>(playlist.channels.size());
        m_adultCount = static_cast<int>(std::count_if(playlist.channels.cbegin(), playlist.channels.cend(),
                                                      [](const Channel &ch) { return ch.adult; }));
        m_guideIds.clear();
        convertFavorites(m_active, playlist.channels);
        refreshSaved();
        appendSaved();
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
    if (!src || !m_count)
        return;
    ++m_epgGeneration;
    m_epgLoadedAt = QDateTime::currentMSecsSinceEpoch(); // also after a failure: try again in some hours, not every minute
    if (src->epgUrl.isEmpty() && src->location == rutubeLocation()) {
        if (QFile::exists(rutubeGuide()))
            parseEpg({rutubeGuide()});
        return;
    }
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
    QtConcurrent::run([files, channels, count = m_count]() {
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
            result.matched += id.isEmpty() || result.ids.size() >= count ? 0 : 1;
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
        setEpgStatus(tr("Телепрограмма есть для %1 из %2 каналов").arg(result.matched).arg(m_count));
        ++m_epgRevision;
        emit epgChanged();
        m_model->refreshProgrammes();
    });
}

void Library::tick()
{
    const Source *src = source(m_active);
    // This guide comes with the list and covers a few hours only.
    if (src && src->location == rutubeLocation() && !m_loading && m_epgLoadedAt
        && QDateTime::currentMSecsSinceEpoch() - m_epgLoadedAt > playlistMaxAge)
        loadPlaylist(true);
    else if (m_epgLoadedAt && !m_loading && QDateTime::currentMSecsSinceEpoch() - m_epgLoadedAt > epgMaxAge)
        loadEpg(false);
    ++m_epgRevision;
    emit epgChanged();
    m_model->refreshProgrammes();
}

QVariantList Library::groups() const
{
    QHash<QString, int> counts;
    int hidden = 0;
    for (int i = 0; i < channelCount(); ++i) {
        if (isLocked(i))
            continue;
        if (isHidden(i)) {
            ++hidden;
            continue;
        }
        for (const QString &group : m_playlist.channels[i].groups)
            ++counts[group];
    }
    QVariantList list{QVariantMap{{"id", ""}, {"name", tr("Все каналы")}, {"count", visibleCount()}},
                      QVariantMap{{"id", "*fav"}, {"name", tr("Избранное")}, {"count", -1}},
                      QVariantMap{{"id", "*recent"}, {"name", tr("Недавние")}, {"count", -1}}};
    for (const QString &group : m_playlist.groups)
        if (counts.value(group) > 0)
            list.append(QVariantMap{{"id", group}, {"name", group}, {"count", counts.value(group)}});
    if (hidden > 0)
        list.append(QVariantMap{{"id", "*hidden"}, {"name", tr("Скрытые")}, {"count", hidden}});
    return list;
}

QVariantMap Library::channel(int index) const
{
    if (index < 0 || index >= m_playlist.channels.size() || isLocked(index))
        return {};
    const Channel &ch = m_playlist.channels[index];
    const Source *src = source(m_active);
    return {{"index", index},
            {"key", uidOf(index)},
            {"number", index < m_count ? index + 1 : 0},
            {"foreign", index >= m_count}, // saved from another playlist
            {"name", ch.name},
            {"logo", ch.logo},
            {"group", ch.group},
            {"url", ch.url},
            {"userAgent", ch.userAgent.isEmpty() && src && index < m_count ? src->userAgent : ch.userAgent},
            {"referrer", ch.referrer},
            {"adult", ch.adult},
            {"hidden", isHidden(index)},
            {"proxied", isProxied(index)},
            {"favorite", isFavorite(index)}};
}

int Library::indexByKey(const QString &key) const
{
    for (int i = 0; i < m_playlist.channels.size(); ++i)
        if (uidOf(i) == key)
            return i;
    return -1;
}

QString Library::uidOf(int index) const
{
    return sourceOf(index) + u'|' + m_playlist.channels.at(index).key();
}

// The channel with everything it takes from its playlist, so that it can be played without it.
Channel Library::snapshot(int index) const
{
    Channel ch = m_playlist.channels.at(index);
    if (index >= m_count)
        return ch;
    ch.source = m_active;
    if (const Source *src = source(m_active)) {
        ch.adult = ch.adult || src->adult;
        if (ch.userAgent.isEmpty())
            ch.userAgent = src->userAgent;
    }
    return ch;
}

void Library::saveFavorites()
{
    QStringList list;
    for (const Channel &ch : std::as_const(m_favorites))
        list.append(toJson(ch));
    openSettings().setValue(QStringLiteral("favoriteChannels"), list);
}

// The open playlist is fresh: addresses in the saved copies of its channels may be out of date.
void Library::refreshSaved()
{
    QHash<QString, QList<int>> places;
    for (const Channel &ch : std::as_const(m_favorites))
        places.insert(ch.key(), {});
    places.insert(m_last.key(), {});
    for (int i = 0; i < m_count; ++i)
        if (const auto it = places.find(m_playlist.channels[i].key()); it != places.end())
            it->append(i);

    // The same channel may be listed twice under one name; then the copy that was chosen wins.
    const auto find = [&](const Channel &saved, bool sameUrl) {
        const QList<int> list = places.value(saved.key());
        for (int i : list)
            if (m_playlist.channels[i].url == saved.url)
                return i;
        return list.isEmpty() || sameUrl ? -1 : list.first();
    };
    bool changed = false;
    bool proxied = false;
    for (qsizetype n = m_favorites.size() - 1; n >= 0; --n) {
        Channel &ch = m_favorites[n];
        const bool orphan = ch.source != m_active && !source(ch.source); // its playlist was removed and may be back
        if (ch.source != m_active && !orphan)
            continue;
        const int i = find(ch, orphan);
        if (i < 0)
            continue;
        if (orphan) {
            m_favoriteSet.remove(::uidOf(ch));
            changed = true;
            if (m_proxied.value(ch.source).contains(ch.key())) {
                m_proxied[m_active].insert(ch.key());
                proxied = true;
            }
            if (m_favoriteSet.contains(uidOf(i))) {
                m_favorites.removeAt(n);
                continue;
            }
            m_favoriteSet.insert(uidOf(i));
        }
        const Channel fresh = snapshot(i);
        changed = changed || toJson(fresh) != toJson(ch);
        ch = fresh;
    }
    if (changed)
        saveFavorites();
    if (proxied) {
        const QSet<QString> &keys = m_proxied[m_active];
        openSettings().setValue(QStringLiteral("proxied/") + m_active, QStringList(keys.cbegin(), keys.cend()));
    }
    if (m_last.source == m_active && !m_last.url.isEmpty()) {
        const int i = find(m_last, false);
        if (i >= 0 && toJson(snapshot(i)) != toJson(m_last)) {
            m_last = snapshot(i);
            openSettings().setValue(QStringLiteral("lastChannel"), toJson(m_last));
        }
    }
}

// Only ever adds to the end, so the indexes in use stay valid.
void Library::appendSaved()
{
    QList<Channel> missing = m_favorites;
    if (!m_last.url.isEmpty() && !m_favoriteSet.contains(::uidOf(m_last)))
        missing.append(m_last);
    if (missing.isEmpty())
        return;
    QSet<QString> have;
    for (int i = 0; i < m_playlist.channels.size(); ++i)
        have.insert(uidOf(i));
    for (const Channel &ch : std::as_const(missing))
        if (!have.contains(::uidOf(ch)))
            m_playlist.channels.append(ch);
}

// Before 0.3 every playlist had its own favourites, and only their keys were kept.
void Library::convertFavorites(const QString &id, const QList<Channel> &channels)
{
    QSettings s = openSettings();
    const QString name = QStringLiteral("favorites/") + id;
    QStringList old = s.value(name).toStringList();
    const Source *src = source(id);
    if (old.isEmpty() || !src)
        return;
    QHash<QString, const Channel *> byKey;
    for (const QString &key : std::as_const(old))
        byKey.insert(key, nullptr);
    for (const Channel &ch : channels)
        if (const auto it = byKey.find(ch.key()); it != byKey.end() && !*it)
            *it = &ch;
    old.removeIf([&](const QString &key) {
        const Channel *found = byKey.value(key);
        if (!found)
            return false; // may appear after a refresh
        Channel ch = *found;
        ch.source = id;
        ch.adult = ch.adult || src->adult;
        if (ch.userAgent.isEmpty())
            ch.userAgent = src->userAgent;
        if (!m_favoriteSet.contains(::uidOf(ch))) {
            m_favoriteSet.insert(::uidOf(ch));
            m_favorites.append(ch);
        }
        return true;
    });
    saveFavorites();
    if (old.isEmpty())
        s.remove(name);
    else
        s.setValue(name, old);
}

void Library::convertOtherFavorites()
{
    const QSettings s = openSettings();
    for (const Source &src : std::as_const(m_sources)) {
        if (src.id == m_active || s.value(QStringLiteral("favorites/") + src.id).toStringList().isEmpty())
            continue;
        const QString builtin = builtinPath(src.location);
        const QString path = isWeb(src.location) ? playlistCache(src.id) : builtin.isEmpty() ? src.location : builtin;
        const QUrl base = isWeb(src.location) ? QUrl(src.location) : builtin.isEmpty() ? QUrl::fromLocalFile(src.location) : QUrl();
        QtConcurrent::run([path, base]() {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) && file.size() <= maxPlaylist ? parseM3u(file.readAll(), base) : Playlist();
        }).then(this, [this, id = src.id](const Playlist &playlist) {
            convertFavorites(id, playlist.channels);
            appendSaved();
            m_model->rebuild();
        });
    }
}

bool Library::isFavorite(int index) const
{
    return !m_favoriteSet.isEmpty() && m_favoriteSet.contains(uidOf(index));
}

void Library::toggleFavorite(int index)
{
    if (index < 0 || index >= m_playlist.channels.size())
        return;
    const QString uid = uidOf(index);
    if (m_favoriteSet.remove(uid)) {
        // A channel of another playlist keeps its place in the list until the next refresh: it may be playing.
        m_favorites.removeIf([&](const Channel &ch) { return ::uidOf(ch) == uid; });
    } else {
        m_favoriteSet.insert(uid);
        m_favorites.append(snapshot(index));
    }
    saveFavorites();
    if (m_model->group() == QLatin1String("*fav"))
        m_model->rebuild();
    else
        m_model->refreshChannel(index);
}

// In the order they were added, whatever playlist is open.
QList<int> Library::favoriteIndexes() const
{
    QHash<QString, QList<int>> places;
    if (!m_favorites.isEmpty())
        for (int i = 0; i < m_playlist.channels.size(); ++i)
            if (isFavorite(i) && !isLocked(i) && !isHidden(i))
                places[uidOf(i)].append(i);
    QList<int> list;
    for (const Channel &ch : m_favorites)
        list.append(places.value(::uidOf(ch)));
    return list;
}

int Library::visibleCount() const
{
    int count = 0;
    for (int i = 0; i < channelCount(); ++i)
        count += isLocked(i) || isHidden(i) ? 0 : 1;
    return count;
}

bool Library::isMarked(const Marks &marks, int index) const
{
    const auto it = marks.constFind(sourceOf(index));
    return it != marks.cend() && !it->isEmpty() && it->contains(m_playlist.channels.at(index).key());
}

bool Library::toggleMark(Marks &marks, const QString &name, int index)
{
    if (index < 0 || index >= m_playlist.channels.size())
        return false;
    const QString key = m_playlist.channels[index].key();
    QSet<QString> &keys = marks[sourceOf(index)];
    if (!keys.remove(key))
        keys.insert(key);
    openSettings().setValue(name + u'/' + sourceOf(index), QStringList(keys.cbegin(), keys.cend()));
    return true;
}

void Library::toggleHidden(int index)
{
    if (!toggleMark(m_hidden, QStringLiteral("hidden"), index))
        return;
    m_model->rebuild();
    emit groupsChanged();
}

void Library::toggleProxied(int index)
{
    if (toggleMark(m_proxied, QStringLiteral("proxied"), index))
        m_model->refreshChannel(index);
}

void Library::markWatched(int index)
{
    if (index < 0 || index >= m_playlist.channels.size())
        return;
    m_last = snapshot(index);
    openSettings().setValue(QStringLiteral("lastChannel"), toJson(m_last));
    const QString key = index < m_count ? m_playlist.channels[index].key() : uidOf(index);
    m_recent.removeAll(key);
    m_recent.prepend(key);
    m_recent = m_recent.mid(0, 30);
    openSettings().setValue(QStringLiteral("recent/") + m_active, m_recent);
}

QList<int> Library::recentIndexes() const
{
    QHash<QString, int> byKey;
    for (int i = static_cast<int>(m_playlist.channels.size()) - 1; i >= 0; --i)
        byKey.insert(i < m_count ? m_playlist.channels[i].key() : uidOf(i), i);
    QList<int> list;
    for (const QString &key : m_recent)
        if (const auto it = byKey.constFind(key); it != byKey.cend() && !isLocked(*it) && !isHidden(*it))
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
