// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import android.content.Context
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.view.SurfaceView
import androidx.annotation.OptIn
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MimeTypes
import androidx.media3.common.PlaybackException
import androidx.media3.common.TrackSelectionOverride
import androidx.media3.common.Tracks
import androidx.media3.common.VideoSize
import androidx.media3.common.text.CueGroup
import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.DefaultDataSource
import androidx.media3.datasource.okhttp.OkHttpDataSource
import androidx.media3.exoplayer.DefaultLoadControl
import androidx.media3.exoplayer.DefaultRenderersFactory
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.source.DefaultMediaSourceFactory
import androidx.media3.extractor.DefaultExtractorsFactory
import androidx.media3.extractor.ts.DefaultTsPayloadReaderFactory
import app.icheiptv.core.Channel
import app.icheiptv.core.PageStream
import app.icheiptv.core.pageStreamRequest
import app.icheiptv.core.parsePageStream
import app.icheiptv.core.vkLiveChannel
import java.io.IOException
import okhttp3.Call
import okhttp3.Callback
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response

/** A live channel arrives no faster than it is shown, so a reserve can only be made by starting later. */
enum class BufferMode(val title: String, val startMs: Int, val megabytes: Int) {
    SMALL("малый", 1000, 16), NORMAL("обычный", 2500, 32), LARGE("большой", 8000, 48)
}

/** Plays one channel and starts it again when it breaks off. Main thread only. */
@OptIn(UnstableApi::class)
class Player(private val context: Context, private val surface: SurfaceView) : androidx.media3.common.Player.Listener {
    private val main = Handler(Looper.getMainLooper())
    private var exo: ExoPlayer? = null
    private var call: Call? = null
    private var retries = 0
    private var asHls = false
    private var token = 0

    var channel: Channel? = null
        private set
    var error = ""
        private set
    var buffering = false
        private set
    var height = 0
        private set
    var buffer = BufferMode.NORMAL
        set(value) {
            if (field == value) return
            field = value
            release()
            if (channel != null) restart()
        }
    var subtitles = false
        set(value) {
            field = value
            exo?.let(::applySubtitles)
        }

    var onChange: () -> Unit = {}
    var onSize: (Float) -> Unit = {}
    var onCues: (CueGroup) -> Unit = {}

    val paused: Boolean get() = exo?.playWhenReady == false
    val hasSubtitles: Boolean get() = tracks(C.TRACK_TYPE_TEXT).isNotEmpty()

    @Volatile private var client = Net.lists

    fun play(target: Channel, through: OkHttpClient) {
        channel = target
        client = through
        restart()
    }

    fun restart() {
        retries = 0
        asHls = false
        start()
    }

    private val retry = Runnable { start() }
    private val stable = Runnable { retries = 0 } // it has been running for a while, so the next break counts from zero
    private val stalled = Runnable { broke() } // no data for too long although the connection is not reported as broken
    private val load = Runnable { load() }

    private fun start() {
        cancel()
        error = ""
        buffering = true
        height = 0
        exo?.stop()
        onChange()
        main.postDelayed(load, 150) // skips the channels passed over while zapping quickly
    }

    private fun cancel() {
        ++token
        call?.cancel()
        call = null
        for (r in listOf(retry, stable, stalled, load)) main.removeCallbacks(r)
    }

    private fun load() {
        val ch = channel ?: return
        main.postDelayed(stalled, 25_000L + buffer.startMs)
        val question = pageStreamRequest(ch.url)
        if (question == null) {
            open(ch.url, ch.userAgent, ch.referrer, asHls || ".m3u8" in ch.url || "m3u8" in ch.url.substringAfter('?', ""))
            return
        }
        // VK signs the stream for the program that asked, and turns a browser's name away.
        val agent = if (vkLiveChannel(ch.url) != null) USER_AGENT else ch.userAgent.ifEmpty { USER_AGENT }
        val mine = token
        fun answer(stream: PageStream) = main.post {
            if (mine != token) return@post
            when {
                stream.url != null -> open(stream.url, agent, ch.referrer, true)
                stream.refusal != null -> fail(stream.refusal)
                else -> broke()
            }
        }
        call = client.newCall(Request.Builder().url(question).header("User-Agent", agent).build()).also {
            it.enqueue(object : Callback {
                override fun onFailure(call: Call, e: IOException) {
                    answer(PageStream())
                }

                override fun onResponse(call: Call, response: Response) {
                    val text = try {
                        response.use { r -> r.body.string() }
                    } catch (_: IOException) {
                        ""
                    }
                    answer(parsePageStream(ch.url, text))
                }
            })
        }
    }

    private val headers = OkHttpDataSource.Factory { client.newCall(it) }

    private fun open(url: String, agent: String, referrer: String, hls: Boolean) {
        val scheme = url.substringBefore("://").lowercase()
        if (scheme !in setOf("http", "https", "rtsp", "udp")) {
            fail("Потоки $scheme:// пока не поддерживаются")
            return
        }
        headers.setUserAgent(agent.ifEmpty { USER_AGENT })
        headers.setDefaultRequestProperties(if (referrer.isEmpty()) emptyMap() else mapOf("Referer" to referrer))
        val player = exo ?: create()
        val item = MediaItem.Builder().setUri(Uri.parse(url))
        if (hls) item.setMimeType(MimeTypes.APPLICATION_M3U8)
        player.setMediaItem(item.build())
        player.playWhenReady = true
        player.prepare()
    }

    private fun create(): ExoPlayer {
        // Some channels never send a full key frame, only recovery points.
        val extractors = DefaultExtractorsFactory().setTsExtractorFlags(DefaultTsPayloadReaderFactory.FLAG_ALLOW_NON_IDR_KEYFRAMES)
        val control = DefaultLoadControl.Builder()
            .setBufferDurationsMs(maxOf(15_000, buffer.startMs * 2), 50_000, buffer.startMs, buffer.startMs * 2)
            .setTargetBufferBytes(buffer.megabytes * 1024 * 1024)
            .setPrioritizeTimeOverSizeThresholds(false)
            .build()
        return ExoPlayer.Builder(context, DefaultRenderersFactory(context).setEnableDecoderFallback(true))
            .setMediaSourceFactory(DefaultMediaSourceFactory(DefaultDataSource.Factory(context, headers), extractors))
            .setLoadControl(control)
            .setAudioAttributes(AudioAttributes.Builder().setUsage(C.USAGE_MEDIA).setContentType(C.AUDIO_CONTENT_TYPE_MOVIE).build(), true)
            .build().also {
                it.setVideoSurfaceView(surface)
                it.addListener(this)
                applySubtitles(it)
                exo = it
            }
    }

    private fun applySubtitles(player: ExoPlayer) {
        player.trackSelectionParameters = player.trackSelectionParameters.buildUpon()
            .setTrackTypeDisabled(C.TRACK_TYPE_TEXT, !subtitles)
            .setPreferredTextLanguages("ru", "en")
            .setSelectUndeterminedTextLanguage(true)
            .setIgnoredTextSelectionFlags(0)
            .setPreferredAudioLanguages("ru")
            .build()
    }

    private fun tracks(type: Int): List<Pair<Tracks.Group, Int>> = exo?.currentTracks?.groups.orEmpty().filter { it.type == type }
        .flatMap { g -> (0 until g.length).filter(g::isTrackSupported).map { g to it } }

    /** Names of the sound tracks and the number of the one that is on. */
    fun audioTracks(): Pair<List<String>, Int> {
        // The qualities of one track are not different tracks.
        val list = tracks(C.TRACK_TYPE_AUDIO).distinctBy { (g, _) -> g }
        val names = list.mapIndexed { i, (g, t) ->
            val f = g.getTrackFormat(t)
            f.label ?: f.language?.let { java.util.Locale.forLanguageTag(it).getDisplayLanguage(java.util.Locale.forLanguageTag("ru")) } ?: "${i + 1}"
        }
        return names to list.indexOfFirst { (g, _) -> g.isSelected }
    }

    fun nextAudio() {
        val player = exo ?: return
        val list = tracks(C.TRACK_TYPE_AUDIO).map { it.first }.distinct()
        if (list.size < 2) return
        val next = list[(list.indexOfFirst { it.isSelected } + 1) % list.size]
        player.trackSelectionParameters = player.trackSelectionParameters.buildUpon()
            .setOverrideForType(TrackSelectionOverride(next.mediaTrackGroup, (0 until next.length).filter(next::isTrackSupported)))
            .build()
    }

    fun togglePause() {
        val player = exo ?: return
        if (channel == null || error.isNotEmpty()) return
        if (player.playWhenReady) {
            player.pause()
        } else {
            player.seekToDefaultPosition() // back to what is on the air now
            player.play()
        }
        onChange()
    }

    fun stop() {
        cancel()
        channel = null
        error = ""
        buffering = false
        exo?.stop()
        onCues(CueGroup.EMPTY_TIME_ZERO)
        onChange()
    }

    /** Gives the decoders back to the system; the channel stays chosen. */
    fun release() {
        cancel()
        exo?.release()
        exo = null
    }

    private fun fail(message: String) {
        cancel()
        exo?.stop()
        buffering = false
        error = message
        onChange()
    }

    private fun broke() {
        if (channel == null) return
        if (retries >= 4) {
            fail("Канал не открывается")
            return
        }
        ++retries
        fail("Нет сигнала, переподключаюсь…")
        main.postDelayed(retry, 2000)
    }

    override fun onPlaybackStateChanged(state: Int) {
        if (channel == null) return
        main.removeCallbacks(stalled)
        when (state) {
            androidx.media3.common.Player.STATE_READY -> {
                buffering = false
                main.removeCallbacks(stable)
                main.postDelayed(stable, 15_000)
            }
            androidx.media3.common.Player.STATE_BUFFERING -> {
                buffering = true
                main.removeCallbacks(stable)
                main.postDelayed(stalled, 25_000L + buffer.startMs)
            }
            androidx.media3.common.Player.STATE_ENDED -> broke()
            else -> return
        }
        onChange()
    }

    override fun onPlayerError(e: PlaybackException) {
        android.util.Log.w("IcheIPTV", "playback: ${e.errorCodeName}") // without the address: it may contain a login
        when (e.errorCode) {
            PlaybackException.ERROR_CODE_BEHIND_LIVE_WINDOW -> exo?.run {
                seekToDefaultPosition()
                prepare()
            }
            PlaybackException.ERROR_CODE_PARSING_CONTAINER_UNSUPPORTED -> if (asHls) fail("Канал передаёт поток, который приставка не умеет показывать") else {
                asHls = true // the address does not say that it is a playlist
                start()
            }
            PlaybackException.ERROR_CODE_DECODING_FORMAT_UNSUPPORTED, PlaybackException.ERROR_CODE_DECODING_FORMAT_EXCEEDS_CAPABILITIES ->
                fail("Приставка не умеет показывать этот формат видео")
            else -> broke()
        }
    }

    override fun onVideoSizeChanged(size: VideoSize) {
        if (size.height <= 0) return
        height = size.height
        onSize(size.width * size.pixelWidthHeightRatio / size.height)
        onChange()
    }

    override fun onRenderedFirstFrame() {
        exo?.videoSize?.let(::onVideoSizeChanged)
    }

    override fun onTracksChanged(tracks: Tracks) = onChange()
    override fun onCues(cues: CueGroup) = onCues.invoke(cues)
}
