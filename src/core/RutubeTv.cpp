// SPDX-License-Identifier: GPL-3.0-or-later
#include "RutubeTv.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamWriter>

namespace {

bool isId(const QString &id)
{
    static const QRegularExpression re(QStringLiteral("^[0-9a-f]{32}$"));
    return re.match(id).hasMatch();
}

QJsonArray results(const QByteArray &page)
{
    return QJsonDocument::fromJson(page).object().value(QLatin1String("results")).toArray();
}

// "Прямой эфир телеканала «Известия»" -> "Известия"
QString channelName(const QString &title)
{
    static const QRegularExpression before(QStringLiteral("^прямой эфир\\b[\\s:.|-]*"),
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression after(QStringLiteral("[\\s:.,|-]*(прямой эфир|прямая трансляция)$"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kind(QStringLiteral("^телеканала?\\s+"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression quoted(QStringLiteral("^[«\"]([^«»\"]*)[»\"]$"));
    QString s = title.simplified();
    for (const QRegularExpression *re : {&before, &after, &kind})
        s.remove(*re);
    s.replace(quoted, QStringLiteral("\\1"));
    return s.simplified();
}

QString attribute(QString value)
{
    return value.simplified().replace(u'"', u'\'');
}

} // namespace

QUrl rutubeListPage(int page, bool programmes)
{
    return QUrl(QStringLiteral("https://rutube.ru/api/v2/video/stream/tvbroadcastinfo/?alias=all&category=1&per_page=100%1&page=%2")
                    .arg(programmes ? QStringLiteral("&tvprogramm=true") : QString()).arg(page));
}

bool rutubeHasMore(const QByteArray &page)
{
    return QJsonDocument::fromJson(page).object().value(QLatin1String("has_next")).toBool();
}

RutubeTv makeRutubeTv(const QList<QByteArray> &channelPages, const QList<QByteArray> &programmePages)
{
    QHash<QString, QJsonArray> schedules;
    for (const QByteArray &page : programmePages)
        for (const QJsonValue &value : results(page))
            if (const QJsonArray schedule = value[QLatin1String("schedule")].toArray(); !schedule.isEmpty())
                schedules.insert(value[QLatin1String("id")].toString(), schedule);

    RutubeTv tv;
    QXmlStreamWriter xml(&tv.guide);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("tv"));
    QSet<QString> seen;
    QString list;
    for (const QByteArray &page : channelPages) {
        for (const QJsonValue &item : results(page)) {
            const QString id = item[QLatin1String("id")].toString();
            const QJsonValue author = item[QLatin1String("author")];
            // The list also has round-the-clock streams of films by private persons. Broadcasters are marked
            // as official, or the site knows their programme.
            if (!isId(id) || seen.contains(id) || !item[QLatin1String("is_livestream")].toBool() || item[QLatin1String("is_paid")].toBool()
                || !(author[QLatin1String("is_official")].toBool() || schedules.contains(id)))
                continue;
            seen.insert(id);
            QString name = channelName(item[QLatin1String("title")].toString());
            if (name.isEmpty())
                name = author[QLatin1String("name")].toString().simplified();
            if (name.isEmpty())
                continue;
            QStringList groups;
            for (const QJsonValue &category : item[QLatin1String("broadcast_category")].toArray())
                if (category[QLatin1String("id")].toInt() != 1) // "all"
                    groups << category[QLatin1String("name")].toString().remove(u';');
            if (item[QLatin1String("is_adult")].toBool())
                groups << QStringLiteral("18+");
            QString logo = author[QLatin1String("avatar_url")].toString();
            if (logo.isEmpty())
                logo = item[QLatin1String("thumbnail_url")].toString();
            list += QStringLiteral("#EXTINF:-1 tvg-id=\"") + id + QStringLiteral("\" tvg-logo=\"") + attribute(logo)
                + QStringLiteral("\" group-title=\"") + attribute(groups.join(u';')) + QStringLiteral("\",") + name
                + QStringLiteral("\nhttps://rutube.ru/live/video/") + id + QStringLiteral("/\n");

            const QJsonArray schedule = schedules.value(id);
            for (const QJsonValue &programme : schedule) {
                const QDateTime start = QDateTime::fromString(programme[QLatin1String("start")].toString(), Qt::ISODate);
                const QDateTime stop = QDateTime::fromString(programme[QLatin1String("stop")].toString(), Qt::ISODate);
                if (!start.isValid() || !stop.isValid() || stop <= start)
                    continue;
                const auto time = [](const QDateTime &t) { return t.toUTC().toString(QStringLiteral("yyyyMMddHHmmss")) + QStringLiteral(" +0000"); };
                xml.writeStartElement(QStringLiteral("programme"));
                xml.writeAttribute(QStringLiteral("start"), time(start));
                xml.writeAttribute(QStringLiteral("stop"), time(stop));
                xml.writeAttribute(QStringLiteral("channel"), id);
                xml.writeTextElement(QStringLiteral("title"), programme[QLatin1String("title")].toString().simplified());
                if (const QString text = programme[QLatin1String("description")].toString().simplified(); !text.isEmpty())
                    xml.writeTextElement(QStringLiteral("desc"), text);
                xml.writeEndElement();
            }
        }
    }
    xml.writeEndElement();
    xml.writeEndDocument();
    if (!list.isEmpty())
        tv.playlist = "#EXTM3U\n" + list.toUtf8();
    return tv;
}

QString rutubeVideoId(const QUrl &url)
{
    const QString host = url.host().toLower();
    if (host != QLatin1String("rutube.ru") && host != QLatin1String("www.rutube.ru"))
        return {};
    static const QRegularExpression re(QStringLiteral("^/(?:live/video|video|play/embed)/([0-9a-f]{32})/?$"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(url.path()).captured(1).toLower();
}

QUrl rutubeStreamRequest(const QString &id)
{
    return QUrl(QStringLiteral("https://rutube.ru/api/play/options/%1/?format=json&no_404=true&mq=all").arg(id));
}

PageStream parseRutubeStream(const QByteArray &data)
{
    const QJsonDocument document = QJsonDocument::fromJson(data);
    if (!document.isObject())
        return {};
    const QJsonObject options = document.object();
    const auto web = [](const QJsonValue &value) {
        const QUrl url(value.toString());
        return url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http") ? url : QUrl();
    };
    PageStream stream;
    for (const QJsonValue &live : options.value(QLatin1String("live_streams"))[QLatin1String("hls")].toArray())
        if (stream.url.isEmpty())
            stream.url = web(live[QLatin1String("url")]);
    if (stream.url.isEmpty())
        stream.url = web(options.value(QLatin1String("video_balancer"))[QLatin1String("m3u8")]); // a recording
    if (stream.url.isEmpty()) {
        stream.refusal = options.value(QLatin1String("detail"))[QLatin1String("languages")][0][QLatin1String("title")].toString().simplified();
        if (stream.refusal.isEmpty())
            stream.refusal = options.value(QLatin1String("detail"))[QLatin1String("type")].toString() == QLatin1String("blocking_rule")
                ? QStringLiteral("RUTUBE не показывает этот канал в вашей стране или через VPN")
                : QStringLiteral("Канал сейчас не в эфире");
    }
    return stream;
}
