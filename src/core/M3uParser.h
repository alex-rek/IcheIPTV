// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Channel.h"

#include <QByteArray>
#include <QUrl>

// baseUrl is where the playlist came from. Relative addresses are resolved against it, and only a playlist from
// the local disk may refer to local files.
Playlist parseM3u(const QByteArray &data, const QUrl &baseUrl);
