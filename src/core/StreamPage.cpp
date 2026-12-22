// SPDX-License-Identifier: GPL-3.0-or-later
#include "StreamPage.h"
#include "RutubeTv.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

QString vkLiveChannel(const QUrl &url)
{
    if (!url.scheme().startsWith(QLatin1String("http")) || url.host().toLower() != QLatin1String("live.vkvideo.ru"))
        return {};
    // Longer paths are recordings and sections of the site.
    static const QRegularExpression re(QStringLiteral("^/(?:app/embed/)?([A-Za-z0-9_-]{1,80})/?$"));
    return re.match(url.path()).captured(1);
}

PageStream parseVkLiveStream(const QByteArray &data)
{
    const QJsonDocument document = QJsonDocument::fromJson(data);
    const QJsonObject stream = document.object();
    if (stream.value(QLatin1String("error")).toString() == QLatin1String("blog_not_found"))
        return {{}, QStringLiteral("На VK Live нет такого канала")};
    if (!stream.contains(QLatin1String("isOnline")))
        return {};
    if (!stream.value(QLatin1String("isOnline")).toBool() || stream.value(QLatin1String("isEnded")).toBool())
        return {{}, QStringLiteral("Канал сейчас не в эфире")};
    if (!stream.value(QLatin1String("hasAccess")).toBool(true) || stream.value(QLatin1String("isPlaybackDisabled")).toBool())
        return {{}, QStringLiteral("VK Live показывает этот эфир не всем")};
    for (const char *list : {"sharedPlayerUrls", "playerUrls"}) {
        for (const QJsonValue &video : stream.value(QLatin1String("data")).toArray()) {
            for (const QJsonValue &option : video[QLatin1String(list)].toArray()) {
                const QUrl url(option[QLatin1String("url")].toString());
                if (option[QLatin1String("type")].toString() == QLatin1String("live_hls") && url.scheme() == QLatin1String("https"))
                    return {url, {}};
            }
        }
    }
    return {{}, QStringLiteral("VK Live не дал видео этого эфира")};
}

QUrl pageStreamRequest(const QUrl &page)
{
    if (const QString id = rutubeVideoId(page); !id.isEmpty())
        return rutubeStreamRequest(id);
    if (const QString channel = vkLiveChannel(page); !channel.isEmpty())
        return QUrl(QStringLiteral("https://api.live.vkvideo.ru/v1/blog/%1/public_video_stream").arg(channel));
    return {};
}

PageStream parsePageStream(const QUrl &page, const QByteArray &answer)
{
    return vkLiveChannel(page).isEmpty() ? parseRutubeStream(answer) : parseVkLiveStream(answer);
}
