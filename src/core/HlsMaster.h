// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QUrl>

// The address of the best quality in an HLS master playlist. Empty when this is not a master playlist, or
// when sound or subtitles come as separate streams, which only the player can put together.
QUrl bestHlsVariant(const QByteArray &data, const QUrl &baseUrl);
