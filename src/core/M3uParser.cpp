// SPDX-License-Identifier: GPL-3.0-or-later
#include "M3uParser.h"
#include "AdultFilter.h"
#include "TextDecoding.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace {

// Reads key="value" pairs and stops at the first comma outside quotes, returning its position (-1: none).
qsizetype readAttributes(QStringView s, QHash<QString, QString> &attrs)
{
    qsizetype i = 0;
    while (i < s.size()) {
        if (s[i] == u',')
            return i;
        if (s[i].isSpace()) {
            ++i;
            continue;
        }
        const qsizetype keyStart = i;
        while (i < s.size() && s[i] != u'=' && s[i] != u',' && !s[i].isSpace())
            ++i;
        const QString key = s.mid(keyStart, i - keyStart).toString().toLower();
        if (i >= s.size() || s[i] != u'=')
            continue; // the duration or a stray word
        ++i;
        qsizetype valueStart = i;
        QStringView value;
        if (i < s.size() && s[i] == u'"') {
            valueStart = ++i;
            const qsizetype end = s.indexOf(u'"', i);
            if (end < 0)
                return s.lastIndexOf(u','); // broken quoting: the name is most likely after the last comma
            value = s.mid(valueStart, end - valueStart);
            i = end + 1;
        } else {
            while (i < s.size() && s[i] != u',' && !s[i].isSpace())
                ++i;
            value = s.mid(valueStart, i - valueStart);
        }
        attrs.insert(key, value.trimmed().toString());
    }
    return -1;
}

bool isWebUrl(const QUrl &url)
{
    return url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");
}

// Returns the address to hand to mpv, or an empty string. A downloaded playlist is untrusted input and mpv
// understands many special protocols, hence the list of allowed ones.
QString streamAddress(const QString &line, const QUrl &baseUrl)
{
    static const QSet<QString> allowed{
        QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("rtmp"), QStringLiteral("rtmps"),
        QStringLiteral("rtsp"), QStringLiteral("rtsps"), QStringLiteral("rtp"), QStringLiteral("udp"),
        QStringLiteral("srt"), QStringLiteral("mms"), QStringLiteral("mmsh")};
    const qsizetype sep = line.indexOf(QLatin1String("://"));
    if (sep > 0) {
        const QString scheme = line.left(sep).toLower();
        if (allowed.contains(scheme))
            return line; // untouched: re-encoding could break signed addresses
        if (scheme == QLatin1String("file") && baseUrl.isLocalFile())
            return QUrl(line).toLocalFile();
        return {};
    }
    if (baseUrl.isLocalFile())
        return QDir::cleanPath(QFileInfo(baseUrl.toLocalFile()).dir().absoluteFilePath(line));
    const QUrl resolved = baseUrl.resolved(QUrl(line));
    return isWebUrl(resolved) ? resolved.toString(QUrl::FullyEncoded) : QString();
}

void applyHeader(Channel &ch, const QString &name, const QString &value)
{
    const QString n = name.trimmed().toLower();
    if (n == QLatin1String("user-agent") || n == QLatin1String("http-user-agent"))
        ch.userAgent = value.trimmed();
    else if (n == QLatin1String("referer") || n == QLatin1String("referrer") || n == QLatin1String("http-referrer")
             || n == QLatin1String("http-referer"))
        ch.referrer = value.trimmed();
}

} // namespace

Playlist parseM3u(const QByteArray &data, const QUrl &baseUrl)
{
    Playlist result;
    const QString text = decodePlaylistText(data);

    // The address may be a single HLS stream rather than a list of channels.
    if (text.contains(QLatin1String("#EXT-X-TARGETDURATION")) || text.contains(QLatin1String("#EXT-X-STREAM-INF"))) {
        Channel ch;
        ch.name = baseUrl.host().isEmpty() ? baseUrl.fileName() : baseUrl.host();
        ch.url = baseUrl.isLocalFile() ? baseUrl.toLocalFile() : baseUrl.toString(QUrl::FullyEncoded);
        result.channels.append(ch);
        return result;
    }

    QSet<QString> seenGroups;
    Channel pending;
    bool hasInfo = false;
    QString extGroup; // #EXTGRP stays in force until the next one

    for (QStringView raw : QStringView(text).split(u'\n')) {
        const QStringView line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith(u"#EXTM3U", Qt::CaseInsensitive)) {
            QHash<QString, QString> attrs;
            readAttributes(line.mid(7), attrs);
            for (const char *key : {"url-tvg", "x-tvg-url", "tvg-url"}) {
                for (const QString &part : attrs.value(QLatin1String(key)).split(u',', Qt::SkipEmptyParts)) {
                    const QUrl url(part.trimmed());
                    if (isWebUrl(url) && !result.epgUrls.contains(part.trimmed()))
                        result.epgUrls.append(part.trimmed());
                }
            }
        } else if (line.startsWith(u"#EXTINF:", Qt::CaseInsensitive)) {
            pending = Channel();
            hasInfo = true;
            const QStringView info = line.mid(8);
            QHash<QString, QString> attrs;
            const qsizetype comma = readAttributes(info, attrs);
            if (comma >= 0)
                pending.name = info.mid(comma + 1).trimmed().toString();
            pending.tvgId = attrs.value(QStringLiteral("tvg-id"));
            pending.tvgName = attrs.value(QStringLiteral("tvg-name"));
            pending.group = attrs.value(QStringLiteral("group-title"));
            pending.tvgShiftHours = attrs.value(QStringLiteral("tvg-shift")).toDouble();
            for (const char *header : {"user-agent", "http-user-agent", "http-referrer"}) {
                const QString value = attrs.value(QLatin1String(header));
                if (!value.isEmpty())
                    applyHeader(pending, QLatin1String(header), value);
            }
            if (isWebUrl(QUrl(attrs.value(QStringLiteral("tvg-logo")))))
                pending.logo = attrs.value(QStringLiteral("tvg-logo"));
            if (pending.name.isEmpty())
                pending.name = pending.tvgName;
        } else if (line.startsWith(u"#EXTGRP:", Qt::CaseInsensitive)) {
            extGroup = line.mid(8).trimmed().toString();
        } else if (line.startsWith(u"#EXTVLCOPT:", Qt::CaseInsensitive)) {
            const QStringView option = line.mid(11);
            const qsizetype eq = option.indexOf(u'=');
            if (eq > 0)
                applyHeader(pending, option.left(eq).toString(), option.mid(eq + 1).toString());
        } else if (!line.startsWith(u'#')) {
            QString address = line.toString();
            // Kodi style: address|User-Agent=...&Referer=...
            const qsizetype bar = address.indexOf(u'|');
            if (bar > 0) {
                for (const QString &pair : address.mid(bar + 1).split(u'&')) {
                    const qsizetype eq = pair.indexOf(u'=');
                    if (eq > 0)
                        applyHeader(pending, pair.left(eq), QUrl::fromPercentEncoding(pair.mid(eq + 1).toUtf8()));
                }
                address.truncate(bar);
            }
            // Without #EXTINF only something that looks like an address counts; otherwise an HTML error page
            // would turn into a list of "channels".
            if (hasInfo || address.contains(QLatin1String("://"))) {
                pending.url = streamAddress(address.trimmed(), baseUrl);
                if (pending.url.isEmpty() || (!hasInfo && address.contains(u'<'))) {
                    ++result.skipped;
                } else {
                    if (pending.name.isEmpty())
                        pending.name = address.section(u'/', -1).section(u'?', 0, 0);
                    if (pending.group.isEmpty())
                        pending.group = extGroup;
                    for (const QString &part : pending.group.split(u';', Qt::SkipEmptyParts)) {
                        const QString group = part.trimmed();
                        if (group.isEmpty() || pending.groups.contains(group))
                            continue;
                        pending.groups.append(group);
                        if (!seenGroups.contains(group)) {
                            seenGroups.insert(group);
                            result.groups.append(group);
                        }
                    }
                    pending.adult = looksAdult(pending);
                    result.channels.append(pending);
                }
            }
            pending = Channel();
            hasInfo = false;
        }
    }
    return result;
}
