// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

// Windows-1251 has to be decoded by hand: Qt built without ICU knows only the Unicode encodings.
QString decodeCp1251(const QByteArray &bytes);

// UTF-8 (with or without BOM) or UTF-16 with BOM; anything that is not valid UTF-8 is taken for Windows-1251.
QString decodePlaylistText(const QByteArray &bytes);
