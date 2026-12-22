// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv.core

import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject

// Television on RUTUBE and pages of VK Live. A page stands in a playlist for a channel: the address of the stream is
// only good for a while, so it is asked for at every start.

const val RUTUBE_LOCATION = "rutube:tv"

/** One of the two: the stream (HLS), or why there is none. Both null: the answer makes no sense, worth another try. */
class PageStream(val url: String? = null, val refusal: String? = null)

private val rutubePage = Regex("^https?://(?:www\\.)?rutube\\.ru/(?:live/video|video|play/embed)/([0-9a-f]{32})/?(?:[?#].*)?$", RegexOption.IGNORE_CASE)
// Longer paths are recordings and sections of the site.
private val vkPage = Regex("^https?://live\\.vkvideo\\.ru/(?:app/embed/)?([A-Za-z0-9_-]{1,80})/?(?:[?#].*)?$", RegexOption.IGNORE_CASE)

fun rutubeVideoId(url: String): String? = rutubePage.find(url)?.groupValues?.get(1)?.lowercase()
fun vkLiveChannel(url: String): String? = vkPage.find(url)?.groupValues?.get(1)

/** What to ask for the stream; null if the address is not such a page. */
fun pageStreamRequest(page: String): String? =
    rutubeVideoId(page)?.let { "https://rutube.ru/api/play/options/$it/?format=json&no_404=true&mq=all" }
        ?: vkLiveChannel(page)?.let { "https://api.live.vkvideo.ru/v1/blog/$it/public_video_stream" }

fun parsePageStream(page: String, answer: String): PageStream {
    val json = try {
        JSONObject(answer)
    } catch (_: JSONException) {
        return PageStream()
    }
    return if (vkLiveChannel(page) != null) vkStream(json) else rutubeStream(json)
}

private fun JSONArray?.objects(): List<JSONObject> = if (this == null) emptyList() else (0 until length()).mapNotNull { optJSONObject(it) }
private fun JSONObject.text(name: String): String = if (isNull(name)) "" else optString(name)

private fun rutubeStream(json: JSONObject): PageStream {
    val live = json.optJSONObject("live_streams")?.optJSONArray("hls").objects().map { it.text("url") }.firstOrNull(::isWeb)
    val url = live ?: json.optJSONObject("video_balancer")?.text("m3u8")?.takeIf(::isWeb) // a recording
    if (url != null) return PageStream(url)
    val detail = json.optJSONObject("detail")
    val reason = detail?.optJSONArray("languages").objects().firstOrNull()?.text("title").orEmpty().simplified()
    return PageStream(
        refusal = when {
            reason.isNotEmpty() -> reason
            detail?.text("type") == "blocking_rule" -> "RUTUBE не показывает этот канал в вашей стране или через VPN"
            else -> "Канал сейчас не в эфире"
        }
    )
}

private fun vkStream(json: JSONObject): PageStream {
    if (json.text("error") == "blog_not_found") return PageStream(refusal = "На VK Live нет такого канала")
    if (!json.has("isOnline")) return PageStream()
    if (!json.optBoolean("isOnline") || json.optBoolean("isEnded")) return PageStream(refusal = "Канал сейчас не в эфире")
    if (!json.optBoolean("hasAccess", true) || json.optBoolean("isPlaybackDisabled"))
        return PageStream(refusal = "VK Live показывает этот эфир не всем")
    for (list in listOf("sharedPlayerUrls", "playerUrls"))
        for (video in json.optJSONArray("data").objects())
            for (option in video.optJSONArray(list).objects())
                if (option.text("type") == "live_hls" && option.text("url").startsWith("https://")) return PageStream(option.text("url"))
    return PageStream(refusal = "VK Live не дал видео этого эфира")
}

/** Page of the list of channels, from 1. With programmes the titles are those of the programmes. */
fun rutubeListPage(page: Int, programmes: Boolean): String =
    "https://rutube.ru/api/v2/video/stream/tvbroadcastinfo/?alias=all&category=1&per_page=100" +
        (if (programmes) "&tvprogramm=true" else "") + "&page=$page"

fun rutubeHasMore(page: String): Boolean = try {
    JSONObject(page).optBoolean("has_next")
} catch (_: JSONException) {
    false
}

class RutubeTv(val playlist: String, val guide: EpgData)

private val nameBefore = Regex("^прямой эфир(?!\\p{L})[\\s:.|-]*", RegexOption.IGNORE_CASE)
private val nameAfter = Regex("[\\s:.,|-]*(прямой эфир|прямая трансляция)$", RegexOption.IGNORE_CASE)
private val nameKind = Regex("^телеканала?\\s+", RegexOption.IGNORE_CASE)
private val nameQuoted = Regex("^[«\"]([^«»\"]*)[»\"]$")

// "Прямой эфир телеканала «Известия»" -> "Известия"
private fun channelName(title: String): String {
    var s = title.simplified()
    for (re in listOf(nameBefore, nameAfter, nameKind)) s = s.replace(re, "")
    return s.replace(nameQuoted, "$1").simplified()
}

/** Makes a playlist (empty if there are no channels) and its guide out of the pages. Throws JSONException. */
fun makeRutubeTv(channelPages: List<String>, programmePages: List<String>): RutubeTv {
    val schedules = HashMap<String, List<JSONObject>>()
    for (page in programmePages)
        for (item in JSONObject(page).optJSONArray("results").objects())
            item.optJSONArray("schedule").objects().takeIf { it.isNotEmpty() }?.let { schedules[item.text("id")] = it }
    val seen = HashSet<String>()
    val guide = HashMap<String, List<Programme>>()
    val list = StringBuilder()
    for (page in channelPages) for (item in JSONObject(page).optJSONArray("results").objects()) {
        val id = item.text("id")
        val author = item.optJSONObject("author") ?: JSONObject()
        // The list also has round-the-clock streams of films by private persons. Broadcasters are marked as official,
        // or the site knows their programme.
        if (rutubeVideoId("https://rutube.ru/video/$id/") == null || !item.optBoolean("is_livestream") || item.optBoolean("is_paid") ||
            !author.optBoolean("is_official") && id !in schedules || !seen.add(id)
        ) continue
        val name = channelName(item.text("title")).ifEmpty { author.text("name").simplified() }
        if (name.isEmpty()) continue
        val groups = item.optJSONArray("broadcast_category").objects().filter { it.optInt("id") != 1 } // "all"
            .map { it.text("name").replace(";", "") } + (if (item.optBoolean("is_adult")) listOf("18+") else emptyList())
        val logo = author.text("avatar_url").ifEmpty { item.text("thumbnail_url") }
        list.append("#EXTINF:-1 tvg-id=\"$id\" tvg-logo=\"${attribute(logo)}\" group-title=\"${attribute(groups.joinToString(";"))}\",$name\n")
            .append("https://rutube.ru/live/video/$id/\n")
        val programmes = schedules[id].orEmpty().mapNotNull {
            val start = isoTime(it.text("start"))
            val stop = isoTime(it.text("stop"))
            if (start < 0 || stop <= start) null else Programme(start, stop, it.text("title").simplified(), it.text("description").simplified())
        }
        if (programmes.isNotEmpty()) guide[id] = tidy(programmes)
    }
    return RutubeTv(if (list.isEmpty()) "" else "#EXTM3U\n$list", EpgData(guide))
}

private fun attribute(value: String) = value.simplified().replace('"', '\'')

// 2026-12-22T15:00:00+03:00 is an XMLTV time with punctuation.
private fun isoTime(value: String): Long {
    if (value.length < 19) return -1
    val zone = value.substring(19).dropWhile { it == '.' || it.isDigit() }
    return parseXmltvTime(value.substring(0, 19).filter(Char::isDigit) + " " + zone)
}
