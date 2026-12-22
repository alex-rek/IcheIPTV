// SPDX-License-Identifier: GPL-3.0-or-later
#include "HlsMaster.h"

#include <QRegularExpression>

QUrl bestHlsVariant(const QByteArray &data, const QUrl &baseUrl)
{
    static const QRegularExpression bandwidth(QStringLiteral("[:,]\\s*BANDWIDTH=(\\d+)"));
    static const QRegularExpression uri(QStringLiteral("[:,]\\s*URI="));
    const QString text = QString::fromUtf8(data);
    if (!text.trimmed().startsWith(QLatin1String("#EXTM3U")))
        return {};

    QUrl best;
    qint64 bestRate = -1;
    qint64 rate = -1; // of the variant whose address comes next
    for (const QString &raw : text.split(u'\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith(QLatin1String("#EXT-X-MEDIA:")) && uri.match(line).hasMatch())
            return {};
        if (line.startsWith(QLatin1String("#EXT-X-STREAM-INF:"))) {
            const auto match = bandwidth.match(line);
            rate = match.hasMatch() ? match.captured(1).toLongLong() : 0;
        } else if (rate >= 0 && !line.isEmpty() && !line.startsWith(u'#')) {
            const QUrl url = baseUrl.resolved(QUrl(line));
            if (rate > bestRate && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))) {
                best = url;
                bestRate = rate;
            }
            rate = -1;
        }
    }
    return best;
}
