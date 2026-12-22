// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv.core

import java.net.URI
import java.net.URLDecoder
import java.nio.ByteBuffer
import java.nio.charset.CharacterCodingException
import java.nio.charset.Charset

fun decodePlaylistText(bytes: ByteArray): String {
    if (bytes.size >= 2) {
        val mark = (bytes[0].toInt() and 0xFF shl 8) or (bytes[1].toInt() and 0xFF)
        if (mark == 0xFFFE || mark == 0xFEFF) return String(bytes, Charsets.UTF_16)
    }
    return try {
        Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString().removePrefix("\uFEFF")
    } catch (_: CharacterCodingException) {
        String(bytes, Charset.forName("windows-1251"))
    }
}

fun isWeb(address: String): Boolean =
    address.startsWith("http://", true) || address.startsWith("https://", true)

// Reads key="value" pairs and stops at the first comma outside quotes, returning its position (-1: none).
private fun readAttributes(s: String, attrs: MutableMap<String, String>): Int {
    var i = 0
    while (i < s.length) {
        if (s[i] == ',') return i
        if (s[i].isWhitespace()) {
            ++i
            continue
        }
        val keyStart = i
        while (i < s.length && s[i] != '=' && s[i] != ',' && !s[i].isWhitespace()) ++i
        val key = s.substring(keyStart, i).lowercase()
        if (i >= s.length || s[i] != '=') continue // the duration or a stray word
        ++i
        val value: String
        if (i < s.length && s[i] == '"') {
            val end = s.indexOf('"', ++i)
            if (end < 0) return s.lastIndexOf(',') // broken quoting: the name is most likely after the last comma
            value = s.substring(i, end)
            i = end + 1
        } else {
            val start = i
            while (i < s.length && s[i] != ',' && !s[i].isWhitespace()) ++i
            value = s.substring(start, i)
        }
        attrs[key] = value.trim()
    }
    return -1
}

private val schemes = setOf("http", "https", "rtmp", "rtmps", "rtsp", "rtsps", "rtp", "udp", "srt")

// The address for the player, or an empty string. A downloaded playlist is untrusted input, hence the allowed schemes.
private fun streamAddress(line: String, base: String): String {
    val sep = line.indexOf("://")
    if (sep > 0) return if (line.substring(0, sep).lowercase() in schemes) line else ""
    if (!isWeb(base)) return ""
    return try {
        URI(base).resolve(line.replace(" ", "%20")).toString().takeIf(::isWeb).orEmpty()
    } catch (_: IllegalArgumentException) {
        ""
    } catch (_: java.net.URISyntaxException) {
        ""
    }
}

private class Entry {
    var name = ""
    var logo = ""
    var group = ""
    var tvgId = ""
    var tvgName = ""
    var userAgent = ""
    var referrer = ""
    var shift = 0.0

    fun header(name: String, value: String) {
        when (name.trim().lowercase()) {
            "user-agent", "http-user-agent" -> userAgent = value.trim()
            "referer", "referrer", "http-referrer", "http-referer" -> referrer = value.trim()
        }
    }
}

fun parseM3u(text: String, base: String = ""): Playlist {
    // The address may be a single HLS stream rather than a list of channels.
    if ("#EXT-X-TARGETDURATION" in text || "#EXT-X-STREAM-INF" in text) {
        val host = base.substringAfter("://").substringBefore('/')
        return Playlist(listOf(Channel(name = host, url = base)))
    }
    val channels = ArrayList<Channel>()
    val groups = LinkedHashSet<String>()
    val epg = LinkedHashSet<String>()
    val splitGroups = HashMap<String, List<String>>() // thousands of channels share a few lists
    var skipped = 0
    var pending = Entry()
    var hasInfo = false
    var extGroup = "" // #EXTGRP stays in force until the next one
    for (raw in text.lineSequence()) {
        val line = raw.trim()
        when {
            line.isEmpty() -> {}
            line.startsWith("#EXTM3U", true) -> {
                val attrs = HashMap<String, String>()
                readAttributes(line.substring(7), attrs)
                for (key in listOf("url-tvg", "x-tvg-url", "tvg-url"))
                    attrs[key]?.split(',')?.map(String::trim)?.filterTo(epg, ::isWeb)
            }
            line.startsWith("#EXTINF:", true) -> {
                pending = Entry()
                hasInfo = true
                val info = line.substring(8)
                val attrs = HashMap<String, String>()
                val comma = readAttributes(info, attrs)
                if (comma >= 0) pending.name = info.substring(comma + 1).trim()
                pending.tvgId = attrs["tvg-id"].orEmpty()
                pending.tvgName = attrs["tvg-name"].orEmpty()
                pending.group = attrs["group-title"].orEmpty()
                pending.shift = attrs["tvg-shift"]?.toDoubleOrNull()?.takeIf { it in -48.0..48.0 } ?: 0.0
                for (header in listOf("user-agent", "http-user-agent", "http-referrer"))
                    attrs[header]?.takeIf(String::isNotEmpty)?.let { pending.header(header, it) }
                attrs["tvg-logo"]?.takeIf(::isWeb)?.let { pending.logo = it }
                if (pending.name.isEmpty()) pending.name = pending.tvgName
            }
            line.startsWith("#EXTGRP:", true) -> extGroup = line.substring(8).trim()
            line.startsWith("#EXTVLCOPT:", true) -> {
                val option = line.substring(11)
                val eq = option.indexOf('=')
                if (eq > 0) pending.header(option.substring(0, eq), option.substring(eq + 1))
            }
            !line.startsWith("#") -> {
                var address = line
                // Kodi style: address|User-Agent=...&Referer=...
                val bar = address.indexOf('|')
                if (bar > 0) {
                    for (pair in address.substring(bar + 1).split('&')) {
                        val eq = pair.indexOf('=')
                        if (eq > 0) pending.header(pair.substring(0, eq), percentDecode(pair.substring(eq + 1)))
                    }
                    address = address.substring(0, bar)
                }
                // Without #EXTINF only something that looks like an address counts; otherwise an HTML error page
                // would turn into a list of "channels".
                if (hasInfo || "://" in address) {
                    val url = streamAddress(address.trim(), base)
                    if (url.isEmpty() || !hasInfo && '<' in address) {
                        ++skipped
                    } else {
                        val group = pending.group.ifEmpty { extGroup }
                        val list = splitGroups.getOrPut(group) {
                            group.split(';').map(String::trim).filter(String::isNotEmpty).distinct()
                        }
                        groups.addAll(list)
                        val name = pending.name.ifEmpty { address.substringAfterLast('/').substringBefore('?') }
                        channels.add(
                            Channel(
                                name, url, pending.logo, group, list, pending.tvgId, pending.tvgName, pending.userAgent,
                                pending.referrer, pending.shift, looksAdult(name, group, url),
                            )
                        )
                    }
                }
                pending = Entry()
                hasInfo = false
            }
        }
    }
    return Playlist(channels, groups.toList(), epg.toList(), skipped)
}

private fun percentDecode(value: String): String = try {
    URLDecoder.decode(value.replace("+", "%2B"), "UTF-8")
} catch (_: IllegalArgumentException) {
    value
}

private val adultWords = Regex(
    "(?<!\\d)18\\s*\\+|\\+\\s*18(?!\\d)|(?<!\\p{L})(xxx|nsfw)(?!\\p{L})|(?<!\\p{L})adults?(?!\\p{L})(?!\\s*swim)|эроти[кч]|" +
        "(?<!\\p{L})порно|(?<!\\p{L})porn|для взрослых|(?<!\\p{L})erotic",
    RegexOption.IGNORE_CASE,
)
private val adultBrands =
    Regex("(?<!\\p{L})(playboy|brazzers|hustler|penthouse|dorcel|redlight)(?!\\p{L})|русская ночь", RegexOption.IGNORE_CASE)

fun looksAdult(name: String, group: String, url: String): Boolean =
    adultWords.containsMatchIn(group) || adultWords.containsMatchIn(name) || adultBrands.containsMatchIn(name) ||
        url.contains("adultiptv.", true)
