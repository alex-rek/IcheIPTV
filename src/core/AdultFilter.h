// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Channel.h"

// Whether the playlist marks the channel as adult: by its group, its name or a well-known source.
bool looksAdult(const Channel &channel);
