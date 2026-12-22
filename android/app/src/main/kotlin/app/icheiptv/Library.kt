// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import android.content.Context
import android.os.Handler
import android.os.Looper
import androidx.core.content.edit
import app.icheiptv.core.*
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.io.IOException
import java.security.SecureRandom
import java.util.UUID
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import javax.crypto.SecretKeyFactory
import javax.crypto.spec.PBEKeySpec
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject

class Source(val id: String, val name: String, val location: String, val epgUrl: String = "", val userAgent: String = "", val adult: Boolean = false)

class Group(val id: String, val name: String, val count: Int)

const val GROUP_ALL = ""
const val GROUP_FAVORITES = "*fav"
const val GROUP_RECENT = "*recent"
const val GROUP_HIDDEN = "*hidden"

private const val HOUR = 3_600_000L
private const val PLAYLIST_AGE = 2 * HOUR
private const val EPG_AGE = 12 * HOUR
private const val MAX_PLAYLIST = 48L * 1024 * 1024
private const val MAX_GUIDE = 400L * 1024 * 1024
private const val ADDRESS_HELP = "Ссылка должна начинаться с http:// или https://"

/** Playlists, channels, favourites and the guide. Used from the main thread only; the work is done on others. */
class Library(private val context: Context) {
    private val prefs = context.getSharedPreferences("icheiptv", Context.MODE_PRIVATE)
    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor()
    private val network = Executors.newFixedThreadPool(6)
    private val cache = File(context.filesDir, "lists").apply { mkdirs() }

    private val all = ArrayList<Source>()
    /** Without the 18+ ones while they are locked. */
    val sources: List<Source> get() = if (unlocked) all else all.filter { !it.adult }
    var unlocked = false // 18+ is hidden until the PIN is entered, and again after leaving the program
        private set
    var lockedCount = 0 // channels of this playlist hidden by that
        private set
    var active = prefs.getString("active", "").orEmpty()
        private set
    var channels: List<Channel> = emptyList() // the open playlist, then the saved channels of others
        private set
    var playlistSize = 0
        private set
    private var playlistGroups: List<String> = emptyList()
    private var epgUrls: List<String> = emptyList()
    private var guide = EpgData()
    private var guideIds: List<String?> = emptyList()
    private val favorites = ArrayList<Channel>()
    private val favoriteUids = HashSet<String>()
    private var last: Channel? = null
    private var hidden: MutableSet<String> = HashSet()
    private val proxied = HashSet(prefs.getStringSet("proxied", emptySet()).orEmpty()) // channels that go through the proxy
    private var recent: List<String> = emptyList()
    @Volatile private var generation = 0
    private var guideAt = 0L

    var loading = false
        private set
    var error = ""
        private set
    var epgStatus = ""
        private set

    var group = prefs.getString("lastGroup", "").orEmpty()
        private set
    var search = ""
        private set
    /** Indexes of the channels shown now. */
    var rows: List<Int> = emptyList()
        private set
    var groups: List<Group> = emptyList()
        private set

    var onChannels: () -> Unit = {} // the list was replaced
    var onStatus: () -> Unit = {}
    var onGuide: () -> Unit = {}

    init {
        for (o in array("sources")) all.add(
            Source(o.getString("id"), o.getString("name"), o.getString("location"), o.optString("epg"), o.optString("agent"), o.optBoolean("adult"))
        )
        for (o in array("favorites")) favorites.add(fromJson(o))
        favorites.mapTo(favoriteUids, ::uid)
        last = prefs.getString("lastChannel", null)?.let { parse(it) }?.let(::fromJson)
        if (source(active)?.adult != false) active = sources.firstOrNull()?.id.orEmpty()
    }

    private fun parse(text: String): JSONObject? = try {
        JSONObject(text)
    } catch (_: JSONException) {
        null
    }

    private fun array(name: String): List<JSONObject> = try {
        JSONArray(prefs.getString(name, "[]")).let { a -> List(a.length()) { a.getJSONObject(it) } }
    } catch (_: JSONException) {
        emptyList()
    }

    fun setting(key: String, fallback: String): String = prefs.getString("ui/$key", fallback) ?: fallback
    fun setSetting(key: String, value: String) = prefs.edit { putString("ui/$key", value) }

    fun source(id: String): Source? = all.find { it.id == id }

    // Playlists

    /** Returns what is wrong, or null. */
    fun saveSource(id: String?, name: String, location: String, epg: String, agent: String): String? {
        var address = location.trim()
        if (address.isNotEmpty() && "://" !in address && '.' in address) address = "http://$address"
        if (!isWeb(address) || address.length < 10) return ADDRESS_HELP
        val guide = epg.trim()
        if (guide.isNotEmpty() && !isWeb(guide)) return "Телепрограмма: $ADDRESS_HELP"
        val title = name.trim().ifEmpty { vkLiveChannel(address) ?: address.substringAfter("://").substringBefore('/') }
        put(Source(id ?: newId(), title, address, guide, agent.simplified(), source(id.orEmpty())?.adult ?: false))
        return null
    }

    fun addFromCatalog(name: String, url: String, epg: String, adult: Boolean) {
        val existing = all.find { it.location == url }
        if (existing != null) activate(existing.id) else put(Source(newId(), name, url, epg, adult = adult))
    }

    private fun newId() = UUID.randomUUID().toString().take(8)

    private fun put(source: Source) {
        val i = all.indexOfFirst { it.id == source.id }
        if (i >= 0) {
            if (all[i].location != source.location) file(source.id, "m3u").delete()
            file(source.id, "guide").delete()
            all[i] = source
        } else {
            all.add(source)
        }
        saveSources()
        activate(source.id)
    }

    fun removeSource(id: String) {
        all.removeAll { it.id == id }
        file(id, "m3u").delete()
        file(id, "guide").delete()
        prefs.edit { remove("hidden/$id").remove("recent/$id") }
        // Favourites stay, and so does their way through the proxy.
        if (proxied.removeAll { it.startsWith("$id|") && it !in favoriteUids }) saveProxied()
        saveSources()
        if (id == active) activate(sources.firstOrNull()?.id.orEmpty())
    }

    fun activate(id: String) {
        if (id != active) {
            group = GROUP_ALL
            search = ""
        }
        active = id
        prefs.edit { putString("active", id) }
        open()
    }

    private fun saveSources() = prefs.edit {
        putString("sources", JSONArray(all.map {
            JSONObject().put("id", it.id).put("name", it.name).put("location", it.location).put("epg", it.epgUrl).put("agent", it.userAgent).put("adult", it.adult)
        }).toString())
    }

    private fun file(id: String, kind: String) = File(cache, "$id.$kind")
    private fun age(file: File): Long = if (file.exists()) System.currentTimeMillis() - file.lastModified() else -1

    /** Shows the open playlist: the stored copy at once, a fresh one when it is old. */
    fun open(force: Boolean = false) {
        val token = ++generation
        val src = source(active)
        if (!force) {
            channels = emptyList()
            playlistSize = 0
            guide = EpgData()
            guideIds = emptyList()
            epgStatus = ""
            hidden = HashSet(prefs.getStringSet("hidden/$active", emptySet()).orEmpty())
            recent = strings("recent/$active")
            appendSaved()
            rebuild()
            onChannels()
        }
        loading = src != null
        error = ""
        onStatus()
        if (src == null) return
        val stored = file(src.id, "m3u")
        val storedAge = age(stored)
        val single = pageStreamRequest(src.location) != null || src.location.startsWith("builtin:")
        val refresh = force || storedAge < 0 || storedAge > PLAYLIST_AGE
        worker.execute {
            if (single) {
                val text = if (src.location.startsWith("builtin:")) context.assets.open(src.location.removePrefix("builtin:")).use { it.reader().readText() }
                else "#EXTM3U\n#EXTINF:-1,${src.name.simplified()}\n${src.location}\n"
                deliver(token, parseM3u(text), false, null)
                return@execute
            }
            if (storedAge >= 0 && !force) {
                val list = parseM3u(decodePlaylistText(stored.readBytes()), src.location)
                deliver(token, list, refresh, readGuide(file(src.id, "guide")))
            }
            if (!refresh) return@execute
            try {
                val list: Playlist
                var fresh: EpgData? = null
                if (src.location == RUTUBE_LOCATION) {
                    val tv = downloadRutube(src)
                    list = parseM3u(tv.playlist)
                    fresh = tv.guide
                    replace(stored) { it.write(tv.playlist.toByteArray()) }
                    writeGuide(file(src.id, "guide"), tv.guide)
                } else {
                    val incoming = file(src.id, "new")
                    download(src.location, src.userAgent, incoming, MAX_PLAYLIST)
                    list = parseM3u(decodePlaylistText(incoming.readBytes()), src.location)
                    if (list.channels.isEmpty()) incoming.delete() else incoming.renameTo(stored)
                }
                if (list.channels.isEmpty()) fail(token, "в плейлисте не найдено ни одного канала")
                else deliver(token, list, false, fresh)
            } catch (e: IOException) {
                fail(token, reason(e))
            } catch (_: JSONException) {
                fail(token, "RUTUBE не прислал список каналов")
            } catch (_: OutOfMemoryError) {
                fail(token, "плейлист слишком большой для этого устройства")
            }
        }
    }

    private fun strings(name: String): List<String> = prefs.getString(name, "").orEmpty().split('\n').filter(String::isNotEmpty)

    private fun fail(token: Int, message: String) = main.post {
        if (token != generation) return@post
        loading = false
        error = "Плейлист не обновлён: $message"
        if (playlistSize > 0) loadGuide(false)
        onStatus()
    }

    private fun deliver(token: Int, list: Playlist, refreshFollows: Boolean, stored: EpgData?) {
        main.post {
            if (token != generation) return@post
            if (list.channels.isEmpty()) return@post
            channels = if (source(active)?.adult == true) list.channels.map { it.copy(adult = true) } else list.channels
            playlistSize = list.channels.size
            playlistGroups = list.groups
            epgUrls = list.epgUrls
            refreshSaved()
            appendSaved()
            if (stored != null) useGuide(stored) else matchGuide()
            rebuild()
            loading = refreshFollows
            onChannels()
            onStatus()
            if (!refreshFollows) loadGuide(false)
        }
    }

    private fun downloadRutube(src: Source): RutubeTv {
        // The site takes seconds for a page, so the usual number of them is asked for at once; a page after the last
        // one is an error and does not matter.
        val pages = Array(2) { HashMap<Int, String>() }
        var failure: IOException? = null
        fun ask(range: IntRange) {
            val jobs = range.flatMap { page -> listOf(0, 1).map { kind -> Triple(kind, page, network.submit(Callable { get(rutubeListPage(page, kind == 1), src.userAgent) })) } }
            for ((kind, page, job) in jobs) try {
                pages[kind][page] = job.get()
            } catch (e: java.util.concurrent.ExecutionException) {
                val cause = e.cause
                if (cause !is IOException) throw e
                if (failure == null || page == 1) failure = cause
            }
        }
        ask(1..3)
        var asked = 3
        while (true) {
            val used = pages.map { got ->
                val list = ArrayList<String>()
                for (page in 1..asked) {
                    list.add(got[page] ?: throw failure ?: IOException()) // half of a list would throw channels out
                    if (!rutubeHasMore(list.last())) break
                }
                list
            }
            if (asked < 10 && used.any { rutubeHasMore(it.last()) }) {
                ++asked
                ask(asked..asked)
                continue
            }
            return makeRutubeTv(used[0], used[1])
        }
    }

    private fun request(url: String, agent: String): Request = try {
        Request.Builder().url(url).header("User-Agent", agent.ifEmpty { USER_AGENT }).build()
    } catch (_: IllegalArgumentException) {
        throw IOException("неверный адрес")
    }

    private class HttpError(val code: Int) : IOException()

    private fun get(url: String, agent: String): String = Net.lists.newCall(request(url, agent)).execute().use {
        if (!it.isSuccessful) throw HttpError(it.code)
        it.body.string()
    }

    private fun download(url: String, agent: String, to: File, limit: Long) {
        Net.lists.newCall(request(url, agent)).execute().use { reply ->
            if (!reply.isSuccessful) throw HttpError(reply.code)
            try {
                to.outputStream().use { out ->
                    val buffer = ByteArray(64 * 1024)
                    var total = 0L
                    val input = reply.body.byteStream()
                    while (true) {
                        val n = input.read(buffer)
                        if (n < 0) break
                        total += n
                        if (total > limit) throw IOException("файл слишком большой")
                        out.write(buffer, 0, n)
                    }
                }
            } catch (e: IOException) {
                to.delete()
                throw e
            }
        }
    }

    // The messages of the system may contain the full address, and with it the subscription's login.
    private fun reason(e: IOException): String {
        android.util.Log.w("IcheIPTV", "download: ${e.javaClass.name}")
        return Net.listProblem(e) ?: describe(e)
    }

    private fun describe(e: IOException): String = when (e) {
        is HttpError -> if (e.code == 407) "прокси не принял логин или пароль" else "сервер ответил ошибкой ${e.code}"
        is java.net.UnknownHostException -> "сервер не найден"
        is java.net.SocketTimeoutException -> "сервер не отвечает"
        is javax.net.ssl.SSLException -> "ошибка защищённого соединения"
        is java.net.ConnectException -> "нет соединения с сервером"
        is java.net.SocketException -> "нет соединения с сетью"
        else -> e.message?.takeIf { m -> m.any { it in 'а'..'я' } } ?: "ошибка сети"
    }

    private fun replace(file: File, write: (java.io.OutputStream) -> Unit) {
        val temp = File(file.path + ".tmp")
        temp.outputStream().buffered(64 * 1024).use(write)
        temp.renameTo(file)
    }

    // Guide

    private fun loadGuide(force: Boolean) {
        val src = source(active) ?: return
        guideAt = System.currentTimeMillis() // also after a failure: try again in some hours, not every minute
        if (src.location == RUTUBE_LOCATION) return // comes with the list
        val urls = if (src.epgUrl.isNotEmpty()) listOf(src.epgUrl) else epgUrls.take(3)
        if (urls.isEmpty()) {
            epgStatus = "В плейлисте нет ссылки на телепрограмму"
            onStatus()
            return
        }
        val store = file(src.id, "guide")
        if (!force && age(store) in 0 until EPG_AGE && guide.programmes.isNotEmpty()) return
        epgStatus = if (guide.programmes.isEmpty()) "Загружается телепрограмма…" else epgStatus
        onStatus()
        val token = generation
        val list = channels
        worker.execute {
            val now = System.currentTimeMillis()
            val programmes = HashMap<String, List<Programme>>()
            val names = HashMap<String, String>()
            var problem = ""
            for (url in urls) {
                if (token != generation) return@execute
                val temp = File(cache, "guide.tmp")
                try {
                    download(url, src.userAgent, temp, MAX_GUIDE)
                    // Margins on both sides leave room for tvg-shift.
                    val data = temp.inputStream().use { parseXmltv(it, list, now - 12 * HOUR, now + 48 * HOUR) }
                    if (data == null) problem = "файл не похож на телепрограмму XMLTV"
                    for ((id, items) in data?.programmes.orEmpty()) if (id !in programmes) programmes[id] = items
                    for ((name, id) in data?.idByName.orEmpty()) if (name !in names) names[name] = id
                } catch (e: IOException) {
                    problem = reason(e)
                } catch (_: OutOfMemoryError) {
                    problem = "она слишком большая для этого устройства"
                } finally {
                    temp.delete()
                }
            }
            val data = EpgData(programmes, names)
            if (programmes.isNotEmpty()) writeGuide(store, data)
            main.post {
                if (token != generation) return@post
                if (programmes.isNotEmpty()) useGuide(data)
                else if (guide.programmes.isEmpty()) epgStatus =
                    if (problem.isEmpty()) "В телепрограмме нет каналов из этого плейлиста" else "Телепрограмма не загружена: $problem"
                onGuide()
                onStatus()
            }
        }
    }

    private fun useGuide(data: EpgData) {
        guide = data
        matchGuide()
        if (data.programmes.isNotEmpty())
            epgStatus = "Телепрограмма есть для ${guideIds.take(playlistSize).count { it != null }} из $playlistSize каналов"
    }

    private fun matchGuide() {
        guideIds = if (guide.programmes.isEmpty()) emptyList() else channels.map(guide::idFor)
    }

    private fun writeGuide(file: File, data: EpgData) = try {
        replace(file) { raw ->
            val out = DataOutputStream(raw)
            out.writeInt(1)
            out.writeInt(data.programmes.size)
            for ((id, list) in data.programmes) {
                out.writeUTF(id)
                out.writeInt(list.size)
                for (p in list) {
                    out.writeLong(p.start)
                    out.writeLong(p.stop)
                    out.writeUTF(p.title.take(2000))
                    out.writeUTF(p.description.take(2000))
                }
            }
            out.writeInt(data.idByName.size)
            for ((name, id) in data.idByName) {
                out.writeUTF(name)
                out.writeUTF(id)
            }
            out.flush()
        }
    } catch (_: IOException) {
        // Without the copy the guide is downloaded again next time.
    }

    private fun readGuide(file: File): EpgData? = try {
        if (!file.exists()) null else DataInputStream(file.inputStream().buffered(64 * 1024)).use { input ->
            if (input.readInt() != 1) return null
            val old = System.currentTimeMillis() - 12 * HOUR
            val programmes = HashMap<String, List<Programme>>()
            repeat(input.readInt()) {
                val id = input.readUTF()
                programmes[id] = List(input.readInt()) { Programme(input.readLong(), input.readLong(), input.readUTF(), input.readUTF()) }
                    .filter { it.stop > old }
            }
            val names = HashMap<String, String>()
            repeat(input.readInt()) { names[input.readUTF()] = input.readUTF() }
            EpgData(programmes, names)
        }
    } catch (_: IOException) {
        null
    }

    /** Once a minute while the program is on the screen. */
    fun tick() {
        if (loading || guideAt == 0L) return
        val age = System.currentTimeMillis() - guideAt
        // The guide of RUTUBE covers a few hours only.
        if (source(active)?.location == RUTUBE_LOCATION && age > PLAYLIST_AGE) open(true)
        else if (age > EPG_AGE) loadGuide(false)
    }

    fun programmes(index: Int): List<Programme> {
        val list = guideIds.getOrNull(index)?.let { guide.programmes[it] } ?: return emptyList()
        val shift = channels[index].shiftMs
        return if (shift == 0L) list else list.map { Programme(it.start + shift, it.stop + shift, it.title, it.description) }
    }

    fun now(index: Int): Programme? {
        val list = guideIds.getOrNull(index)?.let { guide.programmes[it] } ?: return null
        val shift = channels[index].shiftMs
        val now = System.currentTimeMillis() - shift
        val i = list.binarySearch { if (it.stop <= now) -1 else if (it.start > now) 1 else 0 }
        if (i < 0) return null
        val p = list[i]
        return if (shift == 0L) p else Programme(p.start + shift, p.stop + shift, p.title, p.description)
    }

    // What is shown

    fun isLocked(index: Int): Boolean = !unlocked && channels[index].adult
    fun isHidden(index: Int): Boolean = hidden.isNotEmpty() && index < playlistSize && channels[index].key in hidden

    // The PIN. Texts are errors.

    val hasPin: Boolean get() = prefs.contains("pin/hash")

    private fun pinHash(pin: String, salt: ByteArray): String =
        SecretKeyFactory.getInstance("PBKDF2WithHmacSHA1").generateSecret(PBEKeySpec(pin.toCharArray(), salt, 20_000, 160)).encoded.hex()

    private fun ByteArray.hex() = joinToString("") { "%02x".format(it) }

    /** The first one, or a new one while unlocked. */
    fun createPin(pin: String): String? {
        if (hasPin && !unlocked) return "Сначала введите нынешний PIN-код"
        val salt = ByteArray(16).also(SecureRandom()::nextBytes)
        prefs.edit { putString("pin/salt", salt.hex()).putString("pin/hash", pinHash(pin, salt)).putInt("pin/failures", 0) }
        setUnlocked(true)
        return null
    }

    fun unlock(pin: String): String? {
        val now = System.currentTimeMillis()
        val wait = prefs.getLong("pin/blockedUntil", 0) - now
        if (wait > 0) return "Слишком много попыток. Подождите ${(minOf(wait, 60_000) + 999) / 1000} с"
        val salt = prefs.getString("pin/salt", "").orEmpty().chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        val right = hasPin && pinHash(pin, salt) == prefs.getString("pin/hash", null)
        val failures = if (right) 0 else prefs.getInt("pin/failures", 0) + 1
        prefs.edit {
            putInt("pin/failures", failures % 5)
            if (failures >= 5) putLong("pin/blockedUntil", now + 60_000)
        }
        if (!right) return "Неверный PIN-код"
        setUnlocked(true)
        return null
    }

    fun lock() {
        if (unlocked) setUnlocked(false)
    }

    fun removePin() {
        if (!unlocked) return
        prefs.edit { remove("pin/salt").remove("pin/hash").remove("pin/failures").remove("pin/blockedUntil") }
        setUnlocked(false)
    }

    private fun setUnlocked(value: Boolean) {
        unlocked = value
        if (!value && source(active)?.adult == true || active.isEmpty() && sources.isNotEmpty()) {
            activate(sources.firstOrNull()?.id.orEmpty())
        } else {
            rebuild()
            onChannels()
        }
    }

    fun isProxied(index: Int): Boolean = proxied.isNotEmpty() && uidOf(index) in proxied

    fun toggleProxied(index: Int): Boolean {
        val id = uidOf(index)
        val added = proxied.add(id)
        if (!added) proxied.remove(id)
        saveProxied()
        return added
    }

    private fun saveProxied() = prefs.edit { putStringSet("proxied", HashSet(proxied)) }

    fun showGroup(id: String) {
        group = id
        search = ""
        rebuildRows()
    }

    fun showSearch(text: String) {
        search = text.trim()
        rebuildRows()
    }

    private fun rebuild() {
        val counts = HashMap<String, Int>()
        var visible = 0
        var concealed = 0
        lockedCount = (0 until playlistSize).count(::isLocked)
        for (i in 0 until playlistSize) {
            if (isLocked(i)) continue
            if (isHidden(i)) {
                ++concealed
                continue
            }
            ++visible
            for (g in channels[i].groups) counts[g] = (counts[g] ?: 0) + 1
        }
        groups = buildList {
            add(Group(GROUP_ALL, "Все каналы", visible))
            add(Group(GROUP_FAVORITES, "Избранное", -1))
            add(Group(GROUP_RECENT, "Недавние", -1))
            for (g in playlistGroups) counts[g]?.let { add(Group(g, g, it)) }
            if (concealed > 0) add(Group(GROUP_HIDDEN, "Скрытые", concealed))
        }
        if (playlistSize > 0 && groups.none { it.id == group }) group = GROUP_ALL
        rebuildRows()
    }

    private fun rebuildRows() {
        rows = when {
            search.isNotEmpty() -> (0 until playlistSize).filter { !isLocked(it) && !isHidden(it) && channels[it].name.contains(search, true) }
            group == GROUP_FAVORITES -> {
                val places = HashMap<String, Int>()
                for (i in channels.indices.reversed()) if (isFavorite(i) && !isLocked(i) && !isHidden(i)) places[uidOf(i)] = i
                favorites.mapNotNull { places[uid(it)] }
            }
            group == GROUP_RECENT -> {
                val wanted = recent.toHashSet()
                val places = HashMap<String, Int>()
                for (i in channels.indices.reversed()) uidOf(i).let { if (it in wanted && !isLocked(i) && !isHidden(i)) places[it] = i }
                recent.mapNotNull { places[it] }
            }
            group == GROUP_HIDDEN -> (0 until playlistSize).filter { !isLocked(it) && isHidden(it) }
            else -> (0 until playlistSize).filter { !isLocked(it) && !isHidden(it) && (group.isEmpty() || group in channels[it].groups) }
        }
    }

    // Favourites belong to all playlists: a favourite keeps everything it takes to play it without its playlist.

    private fun uid(ch: Channel) = ch.source + "|" + ch.key
    fun uidOf(index: Int): String = (if (index < playlistSize) active else channels[index].source) + "|" + channels[index].key
    fun indexOf(uid: String): Int = channels.indices.firstOrNull { uidOf(it) == uid } ?: -1
    fun isFavorite(index: Int): Boolean = favoriteUids.isNotEmpty() && uidOf(index) in favoriteUids

    /** The channel with what it inherits from its playlist. */
    fun snapshot(index: Int): Channel {
        val ch = channels[index]
        if (index >= playlistSize) return ch
        return ch.copy(source = active, userAgent = ch.userAgent.ifEmpty { source(active)?.userAgent.orEmpty() })
    }

    fun toggleFavorite(index: Int): Boolean {
        val id = uidOf(index)
        val added = favoriteUids.add(id)
        if (added) {
            favorites.add(snapshot(index))
        } else {
            // A channel of another playlist keeps its place in the list until the next refresh: it may be playing.
            favoriteUids.remove(id)
            favorites.removeAll { uid(it) == id }
        }
        saveFavorites()
        if (group == GROUP_FAVORITES) rebuildRows()
        return added
    }

    fun toggleHidden(index: Int): Boolean {
        if (index >= playlistSize) return false
        val key = channels[index].key
        val added = hidden.add(key)
        if (!added) hidden.remove(key)
        prefs.edit { putStringSet("hidden/$active", HashSet(hidden)) }
        rebuild()
        return added
    }

    fun markWatched(index: Int) {
        val ch = snapshot(index)
        if (!ch.adult) last = ch // after a restart it could not be opened anyway
        val id = uidOf(index)
        recent = (listOf(id) + (recent - id)).take(30)
        prefs.edit {
            if (!ch.adult) putString("lastChannel", toJson(ch).toString()).putString("lastGroup", group)
            putString("recent/$active", recent.joinToString("\n"))
        }
    }

    val lastUid: String? get() = last?.let(::uid)

    private fun saveFavorites() = prefs.edit { putString("favorites", JSONArray(favorites.map(::toJson)).toString()) }

    // The open playlist is fresh: addresses in the saved copies of its channels may be out of date.
    private fun refreshSaved() {
        val saved = favorites + listOfNotNull(last)
        val wanted = saved.mapTo(HashSet()) { it.key }
        val places = HashMap<String, ArrayList<Int>>()
        for (i in 0 until playlistSize) channels[i].key.let { if (it in wanted) places.getOrPut(it) { ArrayList() }.add(i) }
        // The same channel may be listed twice under one name; then the copy that was chosen wins.
        fun find(ch: Channel, sameUrl: Boolean): Int? {
            val list = places[ch.key].orEmpty()
            return list.firstOrNull { channels[it].url == ch.url } ?: if (sameUrl) null else list.firstOrNull()
        }
        var changed = false
        for (n in favorites.indices.reversed()) {
            val ch = favorites[n]
            val orphan = ch.source != active && source(ch.source) == null // its playlist was removed and may be back
            if (ch.source != active && !orphan) continue
            val fresh = snapshot(find(ch, orphan) ?: continue)
            if (fresh == ch) continue
            changed = true
            if (orphan) {
                if (proxied.remove(uid(ch))) {
                    proxied.add(uid(fresh))
                    saveProxied()
                }
                favoriteUids.remove(uid(ch))
                if (!favoriteUids.add(uid(fresh))) {
                    favorites.removeAt(n)
                    continue
                }
            }
            favorites[n] = fresh
        }
        if (changed) saveFavorites()
        last?.takeIf { it.source == active }?.let { ch -> find(ch, false)?.let { last = snapshot(it) } }
    }

    private fun appendSaved() {
        val missing = (favorites + listOfNotNull(last)).distinctBy(::uid)
        if (missing.isEmpty()) return
        val wanted = missing.mapTo(HashSet(), ::uid)
        val have = HashSet<String>()
        for (i in channels.indices) uidOf(i).let { if (it in wanted) have.add(it) }
        channels = channels + missing.filter { uid(it) !in have }
    }

    private fun toJson(ch: Channel) = JSONObject().put("name", ch.name).put("url", ch.url).put("logo", ch.logo).put("group", ch.group)
        .put("id", ch.tvgId).put("tvgName", ch.tvgName).put("agent", ch.userAgent).put("referrer", ch.referrer)
        .put("shift", ch.tvgShiftHours).put("adult", ch.adult).put("source", ch.source)

    private fun fromJson(o: JSONObject) = Channel(
        o.optString("name"), o.optString("url"), o.optString("logo"), o.optString("group"),
        o.optString("group").split(';').map(String::trim).filter(String::isNotEmpty), o.optString("id"), o.optString("tvgName"),
        o.optString("agent"), o.optString("referrer"), o.optDouble("shift", 0.0), o.optBoolean("adult"), o.optString("source"),
    )
}
