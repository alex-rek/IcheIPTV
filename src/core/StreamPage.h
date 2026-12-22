// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

// Web pages of live broadcasts that can stand in a playlist for a channel: RUTUBE and VK Live. The address of the
// stream is only good for a while, so it is asked for at every start.

struct PageStream
{
    QUrl url;        // HLS
    QString refusal; // why there is no stream, for the viewer; empty if the answer makes no sense
};

// What to ask for the stream; empty if the address is not such a page.
QUrl pageStreamRequest(const QUrl &page);
PageStream parsePageStream(const QUrl &page, const QByteArray &answer);

// The name of the channel in an address of VK Live, empty for anything else.
QString vkLiveChannel(const QUrl &url);
PageStream parseVkLiveStream(const QByteArray &data);
