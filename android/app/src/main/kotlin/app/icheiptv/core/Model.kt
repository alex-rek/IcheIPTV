// IcheIPTV - IPTV player
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv.core

data class Channel(
    val name: String,
    val url: String,
    val logo: String = "",
    val group: String = "", // as written in the playlist
    val groups: List<String> = emptyList(), // the same split at ";": a channel may belong to several
    val tvgId: String = "",
    val tvgName: String = "",
    val userAgent: String = "",
    val referrer: String = "",
    val tvgShiftHours: Double = 0.0,
    val adult: Boolean = false,
    val source: String = "", // id of the playlist it was saved from; empty for the channels of the open playlist
) {
    /** Identity that survives a playlist refresh: stream addresses often carry tokens that change. */
    val key: String get() = "$tvgId|$name"
    val shiftMs: Long get() = (tvgShiftHours * 3_600_000).toLong()
}

class Playlist(
    val channels: List<Channel> = emptyList(),
    val groups: List<String> = emptyList(), // in playlist order
    val epgUrls: List<String> = emptyList(), // from the #EXTM3U header
    val skipped: Int = 0, // entries dropped because of an unsupported address
)

class Programme(val start: Long, val stop: Long, val title: String, val description: String)

class EpgData(
    val programmes: Map<String, List<Programme>> = emptyMap(), // XMLTV channel id (lower case) -> sorted programmes
    val idByName: Map<String, String> = emptyMap(), // normalised display name -> channel id
) {
    /** The channel's id in the guide, or null. */
    fun idFor(channel: Channel): String? {
        val id = channel.tvgId.lowercase()
        if (id in programmes) return id
        // iptv-org adds the feed to the id ("Channel.ru@HD"); guides often list the channel only.
        id.substringBefore('@').let { if (it != id && it in programmes) return it }
        return idByName[normaliseChannelName(channel.name)]
            ?: channel.tvgName.takeIf { it.isNotEmpty() }?.let { idByName[normaliseChannelName(it)] }
    }
}

fun String.simplified(): String = trim().replace(Regex("\\s+"), " ")
