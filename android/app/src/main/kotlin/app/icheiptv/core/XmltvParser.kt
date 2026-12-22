// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv.core

import java.io.BufferedInputStream
import java.io.InputStream
import java.io.StringReader
import java.util.zip.GZIPInputStream
import javax.xml.parsers.SAXParserFactory
import org.xml.sax.Attributes
import org.xml.sax.InputSource
import org.xml.sax.SAXException
import org.xml.sax.helpers.DefaultHandler

private val quality = setOf("hd", "fhd", "uhd", "sd", "4k", "hevc")

fun normaliseChannelName(name: String): String {
    val words = ArrayList<String>()
    val word = StringBuilder()
    for (c in name.lowercase()) {
        if (c.isLetterOrDigit() || c == '+') {
            word.append(if (c == 'ё') 'е' else c)
        } else if (word.isNotEmpty()) {
            words.add(word.toString())
            word.setLength(0)
        }
    }
    if (word.isNotEmpty()) words.add(word.toString())
    while (words.size > 1 && words.last() in quality) words.removeAt(words.lastIndex)
    return words.joinToString("")
}

/** Milliseconds since the epoch, -1 if this is not a time. */
fun parseXmltvTime(value: String?): Long {
    val text = value?.trim() ?: return -1
    var digits = 0
    while (digits < text.length && text[digits] in '0'..'9') ++digits
    if (digits < 8) return -1
    fun num(pos: Int, len: Int): Int {
        if (digits < pos + len) return 0
        var n = 0
        for (i in pos until pos + len) n = n * 10 + (text[i] - '0')
        return n
    }
    val month = num(4, 2)
    val day = num(6, 2)
    if (month !in 1..12 || day !in 1..31 || num(8, 2) > 23 || num(10, 2) > 59 || num(12, 2) > 59) return -1
    var ms = daysSinceEpoch(num(0, 4), month, day) * 86_400_000L +
        (num(8, 2) * 3600L + num(10, 2) * 60L + num(12, 2)) * 1000L
    val zone = text.substring(digits).trim()
    if (zone.length >= 5 && (zone[0] == '+' || zone[0] == '-')) {
        val hhmm = zone.substring(1).replace(":", "")
        val offset = ((hhmm.take(2).toIntOrNull() ?: 0) * 60 + (hhmm.drop(2).take(2).toIntOrNull() ?: 0)) * 60_000L
        ms += if (zone[0] == '+') -offset else offset
    }
    return ms
}

private fun daysSinceEpoch(year: Int, month: Int, day: Int): Long {
    val y = if (month <= 2) year - 1L else year.toLong()
    val era = Math.floorDiv(y, 400L)
    val yoe = y - era * 400
    val doy = (153 * (month + (if (month > 2) -3 else 9)) + 2) / 5 + day - 1
    return era * 146_097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719_468
}

private const val MAX_DESCRIPTION = 600 // a box has little memory

/** Reads a guide, plain or gzip, and keeps what concerns the given channels and times. Null if this is no guide. */
fun parseXmltv(input: InputStream, channels: List<Channel>, from: Long, to: Long): EpgData? {
    val raw = BufferedInputStream(input, 64 * 1024)
    raw.mark(2)
    val gzip = raw.read() == 0x1F && raw.read() == 0x8B
    raw.reset()
    val data = BufferedInputStream(if (gzip) GZIPInputStream(raw, 64 * 1024) else raw, 64 * 1024)
    data.mark(256)
    val head = ByteArray(200)
    var got = 0
    while (got < head.size) {
        val n = data.read(head, got, head.size - got)
        if (n < 0) break
        got += n
    }
    data.reset()
    val cp1251 = "windows-1251" in String(head, 0, got, Charsets.ISO_8859_1).lowercase()
    val source = if (cp1251) InputSource(data.reader(charset("windows-1251"))) else InputSource(data)
    val handler = XmltvHandler(channels, from, to)
    try {
        SAXParserFactory.newInstance().newSAXParser().parse(source, handler)
    } catch (_: SAXException) {
        // A guide that breaks off is still good up to that place.
    }
    return if (handler.sawTv) handler.finish() else null
}

private class XmltvHandler(channels: List<Channel>, val from: Long, val to: Long) : DefaultHandler() {
    private val wantedIds = HashSet<String>()
    private val wantedNames = HashSet<String>()
    private val acceptedIds = HashSet<String>()
    private val programmes = HashMap<String, ArrayList<Programme>>()
    private val idByName = HashMap<String, String>()
    private val lowerIds = HashMap<String, String>()
    private val text = StringBuilder()
    private var collect = false
    private var russian = false
    private var channelId = ""
    private var keep = false
    private var start = 0L
    private var stop = 0L
    private var title = ""
    private var description = ""
    private var titleRussian = false
    private var descriptionRussian = false
    var sawTv = false

    init {
        for (ch in channels) {
            if (ch.tvgId.isNotEmpty()) {
                val id = ch.tvgId.lowercase()
                wantedIds.add(id)
                wantedIds.add(id.substringBefore('@'))
            }
            wantedNames.add(normaliseChannelName(ch.name))
            if (ch.tvgName.isNotEmpty()) wantedNames.add(normaliseChannelName(ch.tvgName))
        }
        wantedNames.remove("")
        wantedIds.remove("")
    }

    override fun resolveEntity(publicId: String?, systemId: String?) = InputSource(StringReader("")) // xmltv.dtd

    private fun id(value: String?): String = value.orEmpty().let { lowerIds.getOrPut(it) { it.lowercase() } }

    override fun startElement(uri: String?, local: String?, name: String, attrs: Attributes) {
        when (name) {
            "tv" -> sawTv = true
            "channel" -> channelId = id(attrs.getValue("id"))
            "programme" -> {
                channelId = id(attrs.getValue("channel"))
                keep = false
                if (channelId !in acceptedIds && channelId !in wantedIds) return
                title = ""
                description = ""
                titleRussian = false
                descriptionRussian = false
                start = parseXmltvTime(attrs.getValue("start"))
                stop = maxOf(0, parseXmltvTime(attrs.getValue("stop")))
                keep = start in 0 until to && (if (stop == 0L) start >= from else stop > from)
            }
            "display-name" -> begin(attrs)
            "title", "desc" -> if (keep) begin(attrs)
        }
    }

    private fun begin(attrs: Attributes) {
        collect = true
        text.setLength(0)
        russian = attrs.getValue("lang")?.startsWith("ru") == true
    }

    override fun characters(ch: CharArray, start: Int, length: Int) {
        if (collect && text.length < 4000) text.append(ch, start, length)
    }

    override fun endElement(uri: String?, local: String?, name: String) {
        if (name == "programme") {
            if (keep && title.isNotEmpty())
                programmes.getOrPut(channelId) { ArrayList() }.add(Programme(start, stop, title, description))
            keep = false
            return
        }
        if (!collect) return
        when (name) {
            "display-name" -> {
                val key = normaliseChannelName(text.toString())
                if (key in wantedNames) {
                    acceptedIds.add(channelId)
                    idByName.getOrPut(key) { channelId }
                }
            }
            // Several languages: the first one, unless a Russian one follows.
            "title" -> if (title.isEmpty() || russian && !titleRussian) {
                title = text.toString().simplified()
                titleRussian = russian
            }
            "desc" -> if (description.isEmpty() || russian && !descriptionRussian) {
                val full = text.toString().trim()
                description = if (full.length > MAX_DESCRIPTION) full.take(MAX_DESCRIPTION).trimEnd() + "…" else full
                descriptionRussian = russian
            }
            else -> return
        }
        collect = false
    }

    fun finish(): EpgData = EpgData(
        programmes.mapValues { tidy(it.value) },
        idByName.filterValues { it in programmes },
    )
}

/** Sorts, drops duplicates, closes programmes without an end and cuts overlaps. */
fun tidy(list: List<Programme>): List<Programme> {
    val sorted = list.sortedBy { it.start }.distinctBy { it.start }
    return sorted.mapIndexed { i, p ->
        val next = sorted.getOrNull(i + 1)?.start
        val stop = when {
            next != null && (p.stop <= p.start || p.stop > next) -> next
            p.stop <= p.start -> p.start + 3_600_000
            else -> p.stop
        }
        if (stop == p.stop) p else Programme(p.start, stop, p.title, p.description)
    }
}
