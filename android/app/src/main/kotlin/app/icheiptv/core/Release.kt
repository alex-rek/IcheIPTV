// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv.core

import org.json.JSONArray

class Release(val version: String, val url: String, val size: Long, val sha256: String)

private const val TAG = "android-v" // the desktop program is released in the same repository

private fun numbers(version: String) = version.substringBefore('-').split('.').map { it.toIntOrNull() ?: 0 }

fun isNewer(version: String, than: String): Boolean {
    val a = numbers(version)
    val b = numbers(than)
    for (i in 0 until maxOf(a.size, b.size)) {
        val difference = a.getOrElse(i) { 0 } - b.getOrElse(i) { 0 }
        if (difference != 0) return difference > 0
    }
    return false
}

/** The newest Android release in GitHub's answer. A file without a checksum is not offered. */
fun newestRelease(json: String): Release? {
    val list = JSONArray(json)
    var best: Release? = null
    for (i in 0 until list.length()) {
        val o = list.getJSONObject(i)
        val tag = o.optString("tag_name")
        if (!tag.startsWith(TAG) || o.optBoolean("draft") || o.optBoolean("prerelease")) continue
        val version = tag.removePrefix(TAG)
        if (best != null && !isNewer(version, best.version)) continue
        val assets = o.getJSONArray("assets")
        val apk = (0 until assets.length()).map(assets::getJSONObject).find { it.optString("name").endsWith(".apk") } ?: continue
        val sum = apk.optString("digest")
        val url = apk.optString("browser_download_url")
        if (!sum.startsWith("sha256:") || !url.startsWith("https://github.com/")) continue
        best = Release(version, url, apk.optLong("size"), sum.removePrefix("sha256:").lowercase())
    }
    return best
}

private val homeNames = listOf(".local", ".lan", ".home", ".internal", ".localhost", ".home.arpa")
private val ipv4 = Regex("""(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})""")

/** Addresses in the home network (a tuner, a local server) never go through the proxy. */
fun isHomeHost(name: String): Boolean {
    val host = name.trim('[', ']').lowercase().substringBefore('%')
    if (':' in host) return host == "::1" || Regex("^(f[cd]|fe[89ab])[0-9a-f]*:").containsMatchIn(host)
    val ip = ipv4.matchEntire(host) ?: return '.' !in host || homeNames.any(host::endsWith)
    val (a, b) = ip.destructured.toList().map(String::toInt)
    return a == 10 || a == 127 || a == 192 && b == 168 || a == 172 && b in 16..31 || a == 169 && b == 254
}
