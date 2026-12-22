// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "StreamPage.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>

// Television on RUTUBE. The site lists its channels itself; a channel is kept as the address of its page, because
// the address of the stream is only good for a while and is asked for at every start.

// Location of the playlist that is made from that list.
inline QString rutubeLocation() { return QStringLiteral("rutube:tv"); }

// Page of the list, from 1. With programmes the titles are those of the programmes, without them those of the channels.
QUrl rutubeListPage(int page, bool programmes);
bool rutubeHasMore(const QByteArray &page);

struct RutubeTv
{
    QByteArray playlist; // M3U; empty if there are no channels
    QByteArray guide;    // XMLTV
};
RutubeTv makeRutubeTv(const QList<QByteArray> &channelPages, const QList<QByteArray> &programmePages);

// Id of the video if this is the address of a RUTUBE page, empty otherwise.
QString rutubeVideoId(const QUrl &url);
QUrl rutubeStreamRequest(const QString &id);

PageStream parseRutubeStream(const QByteArray &data);
