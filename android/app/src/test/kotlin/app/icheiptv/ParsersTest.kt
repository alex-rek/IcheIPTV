// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import app.icheiptv.core.*
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.GZIPOutputStream
import org.junit.Assert.*
import org.junit.Test

class ParsersTest {
    @Test fun playlist() {
        val list = parseM3u(
            """
            #EXTM3U url-tvg="https://a/epg.xml.gz, https://b/2.xml" x-tvg-url="https://a/epg.xml.gz"
            #EXTINF:-1 tvg-id="One.ru" tvg-logo="https://l/1.png" group-title="Новости;Россия" tvg-shift="+3",Первый, главный
            #EXTVLCOPT:http-user-agent=VLC 3
            http://h/1.m3u8?a=b,c
            #EXTINF:-1 tvg-name="Two",
            #EXTGRP:Кино
            two.ts|User-Agent=My%20App&Referer=http://r/
            #EXTINF:-1,Bad
            file:///etc/passwd
            #EXTINF:-1 group-title="XXX",Night
            https://h/3
            """.trimIndent(), "https://host/lists/p.m3u"
        )
        assertEquals(listOf("https://a/epg.xml.gz", "https://b/2.xml"), list.epgUrls)
        assertEquals(3, list.channels.size)
        assertEquals(1, list.skipped)
        val (one, two, night) = list.channels
        assertEquals("Первый, главный", one.name)
        assertEquals("http://h/1.m3u8?a=b,c", one.url)
        assertEquals("VLC 3", one.userAgent)
        assertEquals(listOf("Новости", "Россия"), one.groups)
        assertEquals(3 * 3_600_000L, one.shiftMs)
        assertEquals("Two", two.name)
        assertEquals("https://host/lists/two.ts", two.url)
        assertEquals("My App", two.userAgent)
        assertEquals("http://r/", two.referrer)
        assertEquals("Кино", two.group)
        assertTrue(night.adult)
        assertFalse(one.adult)
        assertEquals(listOf("Новости", "Россия", "Кино", "XXX"), list.groups)
    }

    @Test fun oddPlaylists() {
        assertTrue(parseM3u("<html><a href=\"http://x\">Error</a></html>").channels.isEmpty())
        assertEquals("https://h/live.m3u8", parseM3u("#EXTM3U\n#EXT-X-TARGETDURATION:6\n", "https://h/live.m3u8").channels.single().url)
        assertEquals("Привет", decodePlaylistText("Привет".toByteArray(charset("windows-1251"))))
        assertEquals("Привет", decodePlaylistText("\uFEFFПривет".toByteArray()))
        assertEquals("Name", parseM3u("#EXTINF:-1 tvg-id=\"x,Name\nhttp://h/1").channels.single().name)
        assertFalse(looksAdult("Adult Swim", "", ""))
        assertFalse(looksAdult("Канал 118+", "", ""))
        assertTrue(looksAdult("Кино 18+", "", ""))
    }

    @Test fun times() {
        assertEquals(0L, parseXmltvTime("19700101000000 +0000"))
        assertEquals(951_782_400_000L, parseXmltvTime("20000229"))
        assertEquals(parseXmltvTime("20261222104500 +0000"), parseXmltvTime("20261222134500 +0300"))
        assertEquals(parseXmltvTime("20261222104500"), parseXmltvTime("20261222054500 -05:00"))
        assertEquals(-1, parseXmltvTime("abc"))
        assertEquals(-1, parseXmltvTime("20261322"))
        assertEquals("первыйканал", normaliseChannelName("Первый канал HD"))
        assertEquals("четв+1", normaliseChannelName("Чётв+1"))
    }

    private val guide = """<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE tv SYSTEM "xmltv.dtd">
        <tv><channel id="C1"><display-name>Первый канал</display-name></channel><channel id="x"><display-name>Чужой</display-name></channel>
        <programme start="20261222110000 +0000" stop="20261222130000 +0000" channel="C1"><title lang="en">News</title><title lang="ru">Новости &amp; погода</title></programme>
        <programme start="20261222100000 +0000" channel="C1"><title>Утро</title><desc>Текст</desc></programme>
        <programme start="20261222120000 +0000" channel="c1"><title>День</title></programme>
        <programme start="20261222120000 +0000" channel="x"><title>Чужое</title></programme>
        <programme start="20270101120000 +0000" channel="C1"><title>Далеко</title></programme>"""

    private fun check(data: EpgData?) {
        val channel = Channel("Первый канал HD", "http://h")
        val list = data!!.programmes[data.idFor(channel)]!!
        assertEquals(listOf("Утро", "Новости & погода", "День"), list.map { it.title })
        assertEquals(list[1].start, list[0].stop) // had no end
        assertEquals(list[2].start, list[1].stop) // overlapped
        assertEquals(3_600_000, list[2].stop - list[2].start)
        assertEquals("Текст", list[0].description)
        assertEquals(1, data.programmes.size)
    }

    @Test fun xmltv() {
        val channels = listOf(Channel("Первый канал HD", "http://h"))
        val from = parseXmltvTime("20261222")
        val to = from + 2 * 86_400_000
        check(parseXmltv("$guide</tv>".byteInputStream(), channels, from, to))
        check(parseXmltv(guide.byteInputStream(), channels, from, to)) // breaks off
        val zip = ByteArrayOutputStream().also { out -> GZIPOutputStream(out).use { it.write("$guide</tv>".toByteArray()) } }
        check(parseXmltv(zip.toByteArray().inputStream(), channels, from, to))
        val old = "$guide</tv>".replace("UTF-8", "windows-1251").toByteArray(charset("windows-1251"))
        check(parseXmltv(old.inputStream(), channels, from, to))
        assertNull(parseXmltv("<html><body>404</body></html>".byteInputStream(), channels, from, to))
        assertNull(parseXmltv("".byteInputStream(), channels, from, to))
        val feed = Channel("Другое", "http://h", tvgId = "C1@HD")
        assertEquals("c1", parseXmltv("$guide</tv>".byteInputStream(), listOf(feed), from, to)!!.idFor(feed))
    }

    @Test fun rutube() {
        val id = "a".repeat(32)
        val known = "c".repeat(32)
        fun item(id: String, title: String, official: Boolean) = """{"id":"$id","title":"$title","is_livestream":true,"is_paid":false,
            "author":{"name":"A","is_official":$official,"avatar_url":"https://x/a.jpg"},
            "broadcast_category":[{"id":1,"name":"Все"},{"id":4,"name":"Федеральные"}]}"""
        val names = """{"has_next":true,"results":[${item(id, "Прямой эфир телеканала «Известия»", true)},${item("b".repeat(32), "ФИЛЬМЫ", false)},
            ${item(known, "\\\"Вся, Уфа\\\". Прямой эфир", false)},${item(id, "again", true)}]}"""
        val programmes = """{"has_next":false,"results":[{"id":"$known","schedule":[
            {"title":"Новости","start":"2026-12-22T13:45:00+03:00","stop":"2026-12-22T15:30:00+03:00","description":null}]}]}"""
        assertTrue(rutubeHasMore(names))
        assertFalse(rutubeHasMore(programmes))
        val tv = makeRutubeTv(listOf(names), listOf(programmes))
        val channels = parseM3u(tv.playlist).channels
        assertEquals(listOf("Известия", "Вся, Уфа"), channels.map { it.name })
        assertEquals(listOf("Федеральные"), channels[0].groups)
        assertEquals(id, rutubeVideoId(channels[0].url))
        val programme = tv.guide.programmes[tv.guide.idFor(channels[1])]!!.single()
        assertEquals(parseXmltvTime("20261222104500"), programme.start)
        assertEquals("", programme.description)
    }

    @Test fun pages() {
        val rutube = "https://rutube.ru/live/video/${"a".repeat(32)}/"
        val vk = "https://live.vkvideo.ru/jove"
        assertEquals("https://api.live.vkvideo.ru/v1/blog/jove/public_video_stream", pageStreamRequest(vk))
        assertTrue(pageStreamRequest(rutube)!!.startsWith("https://rutube.ru/api/play/options/aaaa"))
        for (other in listOf("https://live.vkvideo.ru/", "https://live.vkvideo.ru/jove/record/1", "https://live.vkvideo.ru.example.com/jove",
            "https://notrutube.ru/video/${"a".repeat(32)}/", "https://example.com/a.m3u8")) assertNull(pageStreamRequest(other))
        assertEquals("https://b/i?s=1", parsePageStream(rutube, """{"live_streams":{"hls":[{"url":"https://b/i?s=1"}]}}""").url)
        assertEquals("Нельзя", parsePageStream(rutube, """{"detail":{"languages":[{"title":"Нельзя"}]}}""").refusal)
        assertTrue("VPN" in parsePageStream(rutube, """{"detail":{"type":"blocking_rule","languages":[]}}""").refusal!!)
        assertNull(parsePageStream(rutube, "<html>").refusal)
        val video = """"data":[{"sharedPlayerUrls":[{"type":"live_hls","url":""},{"type":"live_hls","url":"https://v/1.m3u8/sig"}]}]}"""
        assertEquals("https://v/1.m3u8/sig", parsePageStream(vk, """{"isOnline":true,$video""").url)
        assertNull(parsePageStream(vk, """{"isOnline":false,$video""").url)
        assertNull(parsePageStream(vk, """{"error":"internal"}""").refusal)
    }

    @Test fun builtinLists() {
        val list = parseM3u(File("../../catalog/us-ca-sacramento.m3u").readText())
        assertTrue(list.channels.size > 50)
        assertEquals(0, list.skipped)
    }

    @Test
    fun releases() {
        fun one(tag: String, digest: String = "sha256:AB", draft: Boolean = false) =
            """{"tag_name":"$tag","draft":$draft,"prerelease":false,"assets":[{"name":"a.apk","size":5,"digest":"$digest","browser_download_url":"https://github.com/x/$tag.apk"}]}"""
        val all = listOf(one("v9.0.0"), one("android-v0.2.0"), one("android-v0.10.0"), one("android-v0.11.0", ""), one("android-v0.12.0", draft = true))
        val best = newestRelease("[${all.joinToString(",")}]")!!
        assertEquals("0.10.0", best.version)
        assertEquals("ab", best.sha256)
        assertNull(newestRelease("[]"))
        assertTrue(isNewer("0.2", "0.1.9"))
        assertFalse(isNewer("0.2.0", "0.2.0-trial"))
        assertFalse(isNewer("0.2", "0.2.0"))
    }

    @Test
    fun homeHosts() {
        for (h in listOf("10.0.0.1", "192.168.1.5", "172.16.0.1", "127.0.0.1", "nas", "nas.local", "[::1]", "fd00::1", "fe80::1%wlan0")) assertTrue(h, isHomeHost(h))
        for (h in listOf("8.8.8.8", "172.32.0.1", "rutube.ru", "2a00:1450::1", "fdj.example.com")) assertFalse(h, isHomeHost(h))
    }
}
