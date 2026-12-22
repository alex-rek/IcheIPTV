// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.Gravity
import android.view.KeyEvent
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.TextView
import androidx.annotation.OptIn
import androidx.media3.common.util.UnstableApi
import androidx.media3.ui.AspectRatioFrameLayout
import androidx.media3.ui.CaptionStyleCompat
import androidx.media3.ui.SubtitleView
import app.icheiptv.core.Programme
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import org.json.JSONArray

private const val SIDE_WIDTH = 390

private enum class Screen(val title: String) { CHANNELS("Каналы"), GUIDE("Программа"), SOURCES("Плейлисты"), SETTINGS("Настройки"), CATALOG("") }

private class CatalogList(val name: String, val url: String, val epg: String, val note: String, val channels: Int)
private class Country(val name: String, val adult: Boolean, val lists: List<CatalogList>)
private class Setting(val title: String, val value: String, val note: String = "", val action: () -> Unit)

@OptIn(UnstableApi::class)
class MainActivity : Activity() {
    private val main = Handler(Looper.getMainLooper())
    private lateinit var library: Library
    private lateinit var player: Player
    private lateinit var updater: Updater

    // The picture is one for the preview and the full player: only its place changes.
    private lateinit var root: FrameLayout
    private lateinit var video: FrameLayout
    private lateinit var frame: AspectRatioFrameLayout
    private lateinit var surface: SurfaceView
    private lateinit var shutter: View
    private lateinit var subtitleView: SubtitleView
    private lateinit var spinner: ProgressBar
    private lateinit var message: TextView

    private lateinit var browser: FrameLayout
    private val tabs = HashMap<Screen, TextView>()
    private lateinit var searchButton: TextView
    private lateinit var clock: TextView
    private lateinit var playerClock: TextView
    private val pages = HashMap<Screen, View>()
    private lateinit var groupList: RowList
    private lateinit var channelList: RowList
    private lateinit var emptyText: TextView
    private lateinit var infoTitle: TextView
    private lateinit var infoText: TextView
    private lateinit var status: TextView
    private lateinit var guideChannels: RowList
    private lateinit var guideList: RowList
    private lateinit var sourceList: RowList
    private lateinit var settingList: RowList
    private lateinit var countryList: RowList
    private lateinit var catalogList: RowList

    private lateinit var overlay: FrameLayout
    private lateinit var panel: LinearLayout
    private lateinit var panelLogo: RowList
    private lateinit var buttons: LinearLayout
    private lateinit var pauseButton: TextView
    private lateinit var favoriteButton: TextView
    private lateinit var audioButton: TextView
    private lateinit var subtitleButton: TextView
    private lateinit var aspectButton: TextView
    private lateinit var sideList: RowList

    private lateinit var menu: FrameLayout
    private lateinit var menuTitle: TextView
    private lateinit var menuList: RowList
    private var menuItems: List<Pair<String, () -> Unit>> = emptyList()
    private var menuReturn: View? = null
    private lateinit var toast: TextView
    private lateinit var typed: TextView

    private var screen = Screen.CHANNELS
    private var full = false
    private var playing = -1
    private var playingUid = ""
    private var resumeUid: String? = null
    private var waiting = true // go to the channels as soon as they are there
    private var visible = false
    private var programmes: List<Programme> = emptyList()
    private val countries: List<Country> by lazy(::readCatalog)
    private val ru = Locale.forLanguageTag("ru")
    private val timeFormat = SimpleDateFormat("HH:mm", ru)
    private val dayFormat = SimpleDateFormat("EEEE, d MMMM", ru)

    private fun time(ms: Long): String = timeFormat.format(Date(ms))

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        Net.init(applicationContext)
        Logos.init(applicationContext)
        library = Library(applicationContext)
        build()
        player = Player(applicationContext, surface)
        player.buffer = BufferMode.entries.find { it.name == library.setting("buffer", "") } ?: BufferMode.NORMAL
        player.subtitles = library.setting("subtitles", "false") == "true"
        player.onChange = ::showPlayer
        player.onSize = { frame.setAspectRatio(it) }
        player.onCues = { subtitleView.setCues(it.cues) }
        updater = Updater(this) { if (screen == Screen.SETTINGS) showSettings() }
        library.onChannels = ::channelsLoaded
        library.onStatus = ::showStatus
        library.onGuide = ::showGuide
        if (library.setting("resume", "true") == "true") resumeUid = library.lastUid
        openScreen(if (library.sources.isEmpty()) Screen.SOURCES else Screen.CHANNELS)
        library.open()
        showPlayer()
        if (on("autoUpdate")) checkQuietly()
    }

    private fun on(setting: String) = library.setting(setting, "true") == "true"
    private fun toggle(setting: String) = library.setSetting(setting, (!on(setting)).toString())

    /** At most once a day. */
    private fun checkQuietly() {
        val now = System.currentTimeMillis()
        val last = library.setting("updateChecked", "0").toLongOrNull() ?: 0
        if (now - last in 0 until 20 * 3_600_000L) return
        updater.check { fresh ->
            library.setSetting("updateChecked", if (fresh) "0" else now.toString()) // a new one is mentioned at every start
            if (!fresh) return@check
            tabs[Screen.SETTINGS]?.text = "Настройки •"
            notify("Доступна версия ${updater.found?.version}: «Настройки» → «Обновление»", 7000)
        }
    }

    override fun onStart() {
        super.onStart()
        visible = true
        if (player.channel != null) player.restart()
        minute.run()
    }

    override fun onStop() {
        super.onStop()
        visible = false
        main.removeCallbacks(minute)
        lockAdult()
        player.release()
    }

    override fun onDestroy() {
        super.onDestroy()
        main.removeCallbacksAndMessages(null)
        updater.close()
        player.release()
    }

    private val minute = object : Runnable {
        override fun run() {
            clock.text = time(System.currentTimeMillis())
            playerClock.text = clock.text
            library.tick()
            showGuide()
            main.postDelayed(this, 60_000 - System.currentTimeMillis() % 60_000)
        }
    }

    // Layout

    private fun place(w: Int, h: Int, left: Int = 0, top: Int = 0, gravity: Int = Gravity.TOP or Gravity.START) =
        FrameLayout.LayoutParams(size(w), size(h), gravity).apply { setMargins(root.dp(left), root.dp(top), root.dp(left), root.dp(top)) }

    private fun size(v: Int) = if (v < 0) v else root.dp(v)

    private fun build() {
        root = FrameLayout(this).apply { setBackgroundColor(Theme.BACKGROUND) }
        setContentView(root)
        val width = resources.displayMetrics.run { (widthPixels / density).toInt() }
        val height = resources.displayMetrics.run { (heightPixels / density).toInt() }
        val side = 28
        val top = 66
        val right = 300
        val body = height - top - 18
        val content = width - side * 2 - right - 14 // left of the picture

        video = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        frame = AspectRatioFrameLayout(this)
        surface = SurfaceView(this)
        subtitleView = SubtitleView(this).apply {
            setStyle(CaptionStyleCompat(Color.WHITE, 0x90000000.toInt(), Color.TRANSPARENT, CaptionStyleCompat.EDGE_TYPE_NONE, Color.BLACK, null))
        }
        shutter = View(this).apply { setBackgroundColor(Color.BLACK) }
        spinner = ProgressBar(this)
        message = label(this, 14f, Theme.DIM).apply {
            gravity = Gravity.CENTER
            setPadding(dp(12), 0, dp(12), 0)
        }
        frame.addView(surface, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        video.addView(frame, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT, Gravity.CENTER))
        video.addView(shutter, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        video.addView(subtitleView, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        video.addView(spinner, FrameLayout.LayoutParams(root.dp(44), root.dp(44), Gravity.CENTER))
        video.addView(message, FrameLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT, Gravity.CENTER))
        root.addView(video)

        browser = FrameLayout(this)
        root.addView(browser, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        val header = LinearLayout(this).apply { gravity = Gravity.CENTER_VERTICAL }
        header.addView(label(this, 20f, bold = true).apply {
            text = "IcheIPTV"
            setPadding(0, 0, dp(16), 0)
        })
        for (s in Screen.entries) if (s.title.isNotEmpty()) {
            val tab = button(this, s.title) { openScreen(s) }
            tab.setOnKeyListener { _, code, event -> headerKey(code, event) }
            tabs[s] = tab
            header.addView(tab, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).apply { marginEnd = root.dp(8) })
        }
        searchButton = button(this, "Поиск") { askSearch() }
        searchButton.setOnKeyListener { _, code, event -> headerKey(code, event) }
        header.addView(searchButton)
        header.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        clock = label(this, 18f)
        header.addView(clock)
        browser.addView(header, place(width - side * 2, 40, side, 16))

        fun page(s: Screen) = FrameLayout(this).also {
            pages[s] = it
            browser.addView(it, FrameLayout.LayoutParams(size(content), size(body)).apply { setMargins(root.dp(side), root.dp(top), 0, 0) })
        }
        // Channels
        val groupsWidth = 186
        page(Screen.CHANNELS).run {
            groupList = RowList(context, 36) { i, row ->
                val g = library.groups[i]
                row.title = g.name
                row.trailing = if (g.count >= 0) g.count.toString() else ""
                row.chosen = library.search.isEmpty() && g.id == library.group
            }
            groupList.chosenColor = Theme.ACCENT
            // The group under the cursor is open at once.
            groupList.onMove = { openGroup(it) }
            groupList.onOpen = {
                if (library.search.isNotEmpty()) openGroup(it)
                if (channelList.count > 0) channelList.requestFocus() else if (library.loading) waiting = true
            }
            groupList.onEdge = { key ->
                when (key) {
                    KeyEvent.KEYCODE_DPAD_UP -> focusTab()
                    KeyEvent.KEYCODE_DPAD_RIGHT -> channelList.count > 0 && channelList.requestFocus()
                    else -> false
                }
            }
            channelList = channelRows(true)
            channelList.onOpen = { choose(library.rows[it]) }
            channelList.onHold = { channelMenu(library.rows[it]) }
            channelList.onMove = { showInfo() }
            channelList.onEdge = { key ->
                when (key) {
                    KeyEvent.KEYCODE_DPAD_UP -> focusTab()
                    KeyEvent.KEYCODE_DPAD_LEFT -> groupList.requestFocus()
                    else -> false
                }
            }
            emptyText = label(context, 15f, Theme.DIM).apply { gravity = Gravity.CENTER }
            addView(groupList, place(groupsWidth, MATCH_PARENT))
            addView(channelList, FrameLayout.LayoutParams(root.dp(content - groupsWidth - 10), MATCH_PARENT, Gravity.END))
            addView(emptyText, FrameLayout.LayoutParams(root.dp(content - groupsWidth - 50), WRAP_CONTENT, Gravity.END or Gravity.CENTER_VERTICAL))
        }
        // Guide: channels of the open group and the day of the one under the cursor
        page(Screen.GUIDE).run {
            guideChannels = channelRows(false)
            guideChannels.onMove = { showProgrammes() }
            guideChannels.onOpen = { choose(library.rows[it]) }
            guideChannels.onHold = { channelMenu(library.rows[it]) }
            guideChannels.onEdge = { key ->
                when (key) {
                    KeyEvent.KEYCODE_DPAD_UP -> focusTab()
                    KeyEvent.KEYCODE_DPAD_RIGHT -> guideList.count > 0 && guideList.requestFocus()
                    else -> false
                }
            }
            guideList = RowList(context, 40) { i, row ->
                val p = programmes[i]
                val now = System.currentTimeMillis()
                row.number = time(p.start)
                row.title = p.title
                row.chosen = now in p.start until p.stop
                if (row.chosen) row.progress = (now - p.start).toFloat() / (p.stop - p.start)
                else if (i == 0 || dayFormat.format(Date(p.start)) != dayFormat.format(Date(programmes[i - 1].start))) row.trailing = dayFormat.format(Date(p.start))
            }
            guideList.onMove = { showInfo() }
            guideList.onOpen = { choose(library.rows[guideChannels.current]) }
            guideList.onEdge = { key ->
                when (key) {
                    KeyEvent.KEYCODE_DPAD_UP -> focusTab()
                    KeyEvent.KEYCODE_DPAD_LEFT -> guideChannels.requestFocus()
                    else -> false
                }
            }
            guideList.setOnFocusChangeListener { _, _ -> showInfo() }
            addView(guideChannels, place(220, MATCH_PARENT))
            addView(guideList, FrameLayout.LayoutParams(root.dp(content - 230), MATCH_PARENT, Gravity.END))
        }
        // Playlists
        page(Screen.SOURCES).run {
            sourceList = RowList(context, 52) { i, row ->
                when (i) {
                    0 -> {
                        row.title = "Каталог по странам"
                        row.subtitle = "Готовые публичные плейлисты и телеканалы RUTUBE"
                    }
                    1 -> {
                        row.title = "Добавить ссылку"
                        row.subtitle = "Плейлист M3U от провайдера или канал VK Live"
                    }
                    else -> {
                        val s = library.sources[i - 2]
                        row.title = s.name
                        row.chosen = s.id == library.active
                        row.subtitle = if (row.chosen) "Открыт. Удерживайте OK, чтобы обновить, изменить или удалить" else "OK: открыть"
                    }
                }
            }
            sourceList.onOpen = {
                when (it) {
                    0 -> openScreen(Screen.CATALOG)
                    1 -> askSource(null)
                    else -> {
                        stopPlaying()
                        library.activate(library.sources[it - 2].id)
                        openScreen(Screen.CHANNELS)
                    }
                }
            }
            sourceList.onHold = { if (it >= 2) sourceMenu(library.sources[it - 2]) }
            sourceList.onEdge = { it == KeyEvent.KEYCODE_DPAD_UP && focusTab() }
            addView(sourceList, place(content, MATCH_PARENT))
        }
        // Settings
        page(Screen.SETTINGS).run {
            settingList = RowList(context, 52) { i, row ->
                val s = settings[i]
                row.title = s.title
                row.subtitle = s.note
                row.trailing = s.value
            }
            settingList.onOpen = {
                settings[it].action()
                showSettings()
            }
            settingList.onEdge = { it == KeyEvent.KEYCODE_DPAD_UP && focusTab() }
            addView(settingList, place(content, MATCH_PARENT))
        }
        // Catalogue
        page(Screen.CATALOG).run {
            countryList = RowList(context, 36) { i, row ->
                row.title = countries[i].name
                if (isLocked(countries[i])) row.trailing = "PIN"
            }
            catalogList = RowList(context, 54) { i, row ->
                val item = countries[countryList.current].lists[i]
                row.title = item.name
                row.subtitle = "Каналов: ${item.channels}" + if (item.note.isEmpty()) "" else "  ·  ${item.note}"
                if (library.sources.any { it.location == item.url }) row.trailing = "добавлен"
            }
            countryList.onMove = { showLists() }
            countryList.onOpen = { enterCountry() }
            countryList.onEdge = { key ->
                when (key) {
                    KeyEvent.KEYCODE_DPAD_UP -> focusTab()
                    KeyEvent.KEYCODE_DPAD_RIGHT -> enterCountry()
                    else -> false
                }
            }
            catalogList.onOpen = {
                val item = countries[countryList.current].lists[it]
                stopPlaying()
                library.addFromCatalog(item.name, item.url, item.epg, countries[countryList.current].adult)
                openScreen(Screen.CHANNELS)
            }
            catalogList.onEdge = { key ->
                when (key) {
                    KeyEvent.KEYCODE_DPAD_UP -> focusTab()
                    KeyEvent.KEYCODE_DPAD_LEFT -> countryList.requestFocus()
                    else -> false
                }
            }
            addView(countryList, place(groupsWidth, MATCH_PARENT))
            addView(catalogList, FrameLayout.LayoutParams(root.dp(content - groupsWidth - 10), MATCH_PARENT, Gravity.END))
        }
        // Right column under the picture
        val pictureHeight = right * 9 / 16
        previewPlace = FrameLayout.LayoutParams(root.dp(right), root.dp(pictureHeight), Gravity.TOP or Gravity.END)
            .apply { setMargins(0, root.dp(top), root.dp(side), 0) }
        val info = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        infoTitle = label(this, 17f, bold = true).apply { maxLines = 1 }
        infoText = label(this, 13f, Theme.DIM).apply { setLineSpacing(0f, 1.12f) }
        status = label(this, 11f, Theme.DIM).apply { maxLines = 3 }
        info.addView(infoTitle)
        info.addView(infoText, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f).apply { topMargin = root.dp(4) })
        info.addView(status)
        browser.addView(info, FrameLayout.LayoutParams(root.dp(right), root.dp(body - pictureHeight - 10), Gravity.TOP or Gravity.END)
            .apply { setMargins(0, root.dp(top + pictureHeight + 10), root.dp(side), 0) })

        buildOverlay(height)
        buildMenu()
        toast = label(this, 16f).apply {
            setPadding(dp(18), dp(9), dp(18), dp(9))
            background = rounded(this, 0xE8000000.toInt())
            visibility = View.GONE
        }
        root.addView(toast, place(WRAP_CONTENT, WRAP_CONTENT, 0, 24, Gravity.TOP or Gravity.CENTER_HORIZONTAL))
        typed = label(this, 34f).apply {
            setPadding(dp(18), dp(6), dp(18), dp(6))
            background = rounded(this, 0xE8000000.toInt())
            visibility = View.GONE
        }
        root.addView(typed, place(WRAP_CONTENT, WRAP_CONTENT, 28, 58, Gravity.TOP or Gravity.END))
        video.layoutParams = previewPlace
    }

    private lateinit var previewPlace: FrameLayout.LayoutParams

    private fun channelRows(details: Boolean) = RowList(this, 46) { i, row ->
        val index = library.rows[i]
        val ch = library.channels[index]
        row.title = ch.name
        row.logo = ch.logo
        row.chosen = index == playing
        if (details) {
            row.number = if (index < library.playlistSize) (index + 1).toString() else " "
            row.star = library.isFavorite(index)
        }
        library.now(index)?.let {
            row.subtitle = it.title
            row.progress = (System.currentTimeMillis() - it.start).toFloat() / maxOf(1, it.stop - it.start)
        }
    }

    private fun buildOverlay(height: Int) {
        overlay = FrameLayout(this).apply {
            isFocusable = true
            isFocusableInTouchMode = true
            if (android.os.Build.VERSION.SDK_INT >= 26) defaultFocusHighlightEnabled = false
            visibility = View.GONE
            setOnKeyListener { _, code, event -> playerKey(code, event) }
            setOnClickListener { showPanel(true) }
        }
        panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(28), dp(50), dp(28), dp(20))
            background = GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, intArrayOf(0, 0xC0000000.toInt(), 0xF0000000.toInt()))
        }
        // One row with the logo, the channel, what is on and how much of it has passed.
        panelLogo = RowList(this, 58) { _, row ->
            val index = playing
            if (index !in library.channels.indices) return@RowList
            val now = library.now(index)
            row.logo = library.channels[index].logo
            row.title = titleOf(index) + if (player.height > 0) "   ·   ${player.height}p" else ""
            row.subtitle = now?.let { "${time(it.start)} – ${time(it.stop)}   ${it.title}" } ?: ""
            if (now != null) {
                row.progress = (System.currentTimeMillis() - now.start).toFloat() / maxOf(1, now.stop - now.start)
                library.programmes(index).firstOrNull { it.start >= now.stop }?.let { row.trailing = "Далее в ${time(it.start)}: ${it.title}" }
            }
        }
        panelLogo.isFocusable = false
        panelLogo.isFocusableInTouchMode = false
        buttons = LinearLayout(this)
        fun add(text: String, action: () -> Unit) = button(this, text) {
            action()
            showPanel(false)
        }.also { b ->
            b.setOnKeyListener { _, code, event -> buttonKey(b, code, event) }
            buttons.addView(b, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).apply { marginEnd = root.dp(8) })
        }
        add("К списку") { closePlayer() }
        add("Предыдущий") { zap(-1) }
        pauseButton = add("Пауза") { player.togglePause() }
        add("Следующий") { zap(1) }
        favoriteButton = add("") { toggleFavorite(playing) }
        audioButton = add("") { player.nextAudio() }
        subtitleButton = add("") { toggleSubtitles() }
        aspectButton = add("") {
            aspect = (aspect + 1) % aspects.size
            applyAspect()
        }
        panel.addView(panelLogo, LinearLayout.LayoutParams(MATCH_PARENT, root.dp(58)))
        panel.addView(buttons, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply { topMargin = root.dp(8) })
        playerClock = label(this, 22f, 0xE6FFFFFF.toInt()).apply { setShadowLayer(dp(3).toFloat(), 0f, dp(1).toFloat(), Color.BLACK) }
        overlay.addView(playerClock, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.TOP or Gravity.END)
            .apply { setMargins(0, root.dp(18), root.dp(28), 0) })
        showClock()
        overlay.addView(panel, FrameLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT, Gravity.BOTTOM))
        sideList = channelRows(true).apply {
            setBackgroundColor(Theme.OVER)
            visibility = View.GONE
            onOpen = {
                val index = library.rows[it]
                if (index == playing && player.error.isEmpty()) hideSide() else play(index)
            }
            onHold = { channelMenu(library.rows[it]) }
            onEdge = { key ->
                if (key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT) hideSide()
                true
            }
            onMove = { main.removeCallbacks(hideAll); main.postDelayed(hideAll, 12_000) }
        }
        overlay.addView(sideList, FrameLayout.LayoutParams(root.dp(SIDE_WIDTH), root.dp(height)))
        root.addView(overlay, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
    }

    private fun buildMenu() {
        menu = FrameLayout(this).apply {
            setBackgroundColor(0x90000000.toInt())
            visibility = View.GONE
            isClickable = true
        }
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(14), dp(16), dp(14))
            background = rounded(this, Theme.PANEL)
        }
        menuTitle = label(this, 17f, bold = true).apply {
            maxLines = 3
            setPadding(dp(8), 0, dp(8), dp(8))
        }
        menuList = RowList(this, 42) { i, row -> row.title = menuItems[i].first }
        menuList.onEdge = { true } // nothing behind the menu is reachable
        menuList.onOpen = {
            val action = menuItems[it].second
            closeMenu()
            action()
        }
        box.addView(menuTitle)
        box.addView(menuList, LinearLayout.LayoutParams(MATCH_PARENT, 0))
        menu.addView(box, place(400, WRAP_CONTENT, 0, 0, Gravity.CENTER))
        root.addView(menu, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
    }

    private fun openMenu(title: String, items: List<Pair<String, () -> Unit>>) {
        if (menu.visibility != View.VISIBLE) menuReturn = currentFocus
        menuItems = items
        menuTitle.text = title
        menuList.layoutParams = menuList.layoutParams.apply { this.height = root.dp(42 * items.size) }
        menu.visibility = View.VISIBLE
        menuList.show(items.size, 0)
        menuList.requestFocus()
    }

    private fun closeMenu() {
        menu.visibility = View.GONE
        val back = menuReturn
        if (back == null || !back.isShown || !back.requestFocus()) enter()
    }

    // Screens

    private fun openScreen(next: Screen) {
        screen = next
        for ((s, page) in pages) page.visibility = if (s == next) View.VISIBLE else View.GONE
        for ((s, tab) in tabs) {
            val on = s == next || s == Screen.SOURCES && next == Screen.CATALOG
            tab.background = buttonBackground(tab, if (on) Theme.ACCENT else Theme.RAISED)
        }
        when (next) {
            Screen.CHANNELS -> showChannels()
            Screen.GUIDE -> {
                guideChannels.show(library.rows.size, maxOf(0, library.rows.indexOf(playing)))
                showProgrammes()
            }
            Screen.SOURCES -> sourceList.show(library.sources.size + 2)
            Screen.CATALOG -> {
                countryList.show(countries.size)
                showLists()
            }
            Screen.SETTINGS -> showSettings()
        }
        showInfo()
        enter()
    }

    private fun isLocked(country: Country) = country.adult && !library.unlocked

    private fun showLists() {
        val country = countries.getOrNull(countryList.current)
        catalogList.show(if (country == null || isLocked(country)) 0 else country.lists.size, 0)
    }

    private fun enterCountry(): Boolean {
        if (isLocked(countries[countryList.current])) askPin(false) {
            showLists()
            catalogList.requestFocus()
        } else {
            catalogList.requestFocus()
        }
        return true
    }

    private var settings: List<Setting> = emptyList()
    private var proxyTest = ""

    private fun showSettings() {
        fun yes(setting: String) = if (on(setting)) "да" else "нет"
        val server = Net.server
        settings = buildList {
            add(Setting("При запуске включать последний канал", yes("resume")) { toggle("resume") })
            add(Setting("Часы в плеере", yes("clock"), "В правом верхнем углу, поверх видео") {
                toggle("clock")
                showClock()
            })
            add(Setting("Субтитры, если они есть у канала", if (player.subtitles) "включены" else "выключены") { toggleSubtitles() })
            add(Setting("Буфер", player.buffer.title, "Больше: реже остановки, но канал включается дольше") {
                player.buffer = BufferMode.entries[(player.buffer.ordinal + 1) % BufferMode.entries.size]
                library.setSetting("buffer", player.buffer.name)
            })
            add(Setting("Защита 18+", if (!library.hasPin) "PIN-код не задан" else if (library.unlocked) "открыто" else "закрыто", when {
                library.unlocked -> "Каналы 18+ видны, пока вы не выйдете из программы"
                library.lockedCount > 0 -> "Скрыто каналов в этом плейлисте: ${library.lockedCount}"
                else -> "Каналы и плейлисты 18+ скрыты"
            }) { adultMenu() })
            add(Setting("Прокси", Net.mode.title, when (Net.mode) {
                ProxyMode.OFF -> ""
                ProxyMode.ALL -> "Плейлисты, программа, логотипы и каналы http и https"
                ProxyMode.SELECTED -> "Отметьте канал: удерживайте на нём OK и выберите «Через прокси»"
            }) { proxyMenu() })
            add(Setting("Прокси-сервер", if (server.host.isEmpty()) "не указан" else (if (server.socks) "SOCKS5  " else "HTTP  ") + "${server.host}:${server.port}") { askProxy() })
            if (server.host.isNotEmpty()) add(Setting("Проверить прокси", proxyTest) { testProxy() })
            add(Setting("Обновление", updater.status, updater.found?.let { "Нажмите OK, чтобы установить ${it.version}" } ?: "Нажмите OK, чтобы проверить") { updateMenu() })
            add(Setting("Проверять обновления при запуске", yes("autoUpdate"), "Не чаще раза в день") { toggle("autoUpdate") })
            add(Setting("О программе", BuildConfig.VERSION_NAME, "Artic Fox Apps, лицензия GPL-3.0-or-later. Своих каналов у программы нет") {})
        }
        settingList.show(settings.size)
    }

    private fun showClock() {
        playerClock.visibility = if (on("clock")) View.VISIBLE else View.GONE
    }

    private fun updateMenu() {
        val release = updater.found
        if (release == null) {
            updater.check()
            return
        }
        if (updater.busy) return
        openMenu("Версия ${release.version}, ${"%.1f".format(ru, release.size / 1048576.0)} МБ. Сейчас установлена ${BuildConfig.VERSION_NAME}", listOf(
            "Скачать и установить" to { updater.install() },
            "Позже" to {},
        ))
    }

    private fun proxyMenu() = openMenu("Что идёт через прокси", listOf(
        "Ничего, прокси выключен" to { setProxyMode(ProxyMode.OFF) },
        "Всё: плейлисты и каналы" to { setProxyMode(ProxyMode.ALL) },
        "Только выбранные каналы" to { setProxyMode(ProxyMode.SELECTED) },
    ))

    private fun setProxyMode(mode: ProxyMode) {
        if (mode != ProxyMode.OFF && Net.server.host.isEmpty()) {
            askProxy(mode)
            return
        }
        Net.setMode(applicationContext, mode)
        proxyChanged()
    }

    private fun proxyChanged() {
        proxyTest = ""
        showSettings()
        if (playing >= 0) play(playing)
        if (library.error.isNotEmpty()) library.open(true)
    }

    private fun testProxy() {
        proxyTest = "проверяю…"
        val server = Net.server
        Net.test {
            if (server !== Net.server) return@test
            proxyTest = it
            if (screen == Screen.SETTINGS) showSettings()
        }
    }

    private fun askProxy(mode: ProxyMode? = null) {
        val server = Net.server
        var socks = server.socks
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(22), dp(8), dp(22), 0)
        }
        fun kind() = if (socks) "Тип: SOCKS5" else "Тип: HTTP"
        lateinit var type: TextView
        type = button(this, kind()) {
            socks = !socks
            type.text = kind()
        }
        val uri = InputType.TYPE_TEXT_VARIATION_URI
        val host = field(this, "Адрес, например proxy.example.com", server.host, uri)
        val port = field(this, "Порт", if (server.port > 0) server.port.toString() else "", 0).apply { inputType = InputType.TYPE_CLASS_NUMBER }
        val user = field(this, "Логин (если нужен)", server.user, InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS)
        val password = field(this, "Пароль", server.password, InputType.TYPE_TEXT_VARIATION_PASSWORD)
        box.addView(type, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT))
        for (f in listOf(host, port, user, password)) box.addView(f)
        val dialog = AlertDialog.Builder(this).setTitle("Прокси-сервер").setView(box)
            .setPositiveButton("Сохранить", null).setNegativeButton("Отмена", null).create()
        dialog.show()
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            val problem = Net.save(applicationContext, socks, host.text.toString(), port.text.toString(), user.text.toString(), password.text.toString())
            if (problem != null) {
                notify(problem)
                (if ("порт" in problem) port else host).run {
                    error = problem
                    requestFocus()
                }
                return@setOnClickListener
            }
            dialog.dismiss()
            if (mode != null) Net.setMode(applicationContext, mode)
            proxyChanged()
            testProxy()
            showSettings()
        }
    }

    // 18+

    private fun adultMenu() {
        if (!library.unlocked) {
            askPin(false) { showSettings() }
            return
        }
        openMenu("Защита 18+", listOf(
            "Закрыть сейчас" to {
                lockAdult()
                showSettings()
            },
            "Сменить PIN-код" to { askPin(true) { notify("PIN-код изменён") } },
            "Убрать PIN-код" to {
                openMenu("Убрать PIN-код? Каналы 18+ снова скроются", listOf("Оставить" to {}, "Убрать" to {
                    stopAdult()
                    library.removePin()
                    showSettings()
                }))
            },
        ))
    }

    private fun stopAdult() {
        if (playing in library.channels.indices && library.channels[playing].adult) stopPlaying()
    }

    private fun lockAdult() {
        pinDialog?.dismiss()
        if (!library.unlocked) return
        stopAdult()
        library.lock()
        if (screen == Screen.SOURCES || screen == Screen.CATALOG) openScreen(Screen.SOURCES)
    }

    private var pinDialog: AlertDialog? = null

    /** Asks for the PIN, or for a new one when there is none yet or create is set. */
    private fun askPin(create: Boolean, done: () -> Unit) {
        val creating = create || !library.hasPin
        var pin = ""
        var first = ""
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            setPadding(dp(22), dp(16), dp(22), dp(16))
            setBackgroundColor(Theme.PANEL)
        }
        val title = label(this, 18f, bold = true).apply { gravity = Gravity.CENTER }
        val note = label(this, 13f, Theme.DIM).apply {
            text = if (creating) "Раздел 18+ только для совершеннолетних" else "Каналы 18+ откроются до выхода из программы"
            gravity = Gravity.CENTER
        }
        val dots = label(this, 28f, Theme.ACCENT).apply {
            letterSpacing = 0.4f
            gravity = Gravity.CENTER
        }
        fun show() {
            title.text = if (!creating) "Введите PIN-код" else if (first.isEmpty()) "Придумайте PIN-код" else "Повторите PIN-код"
            dots.text = "●".repeat(pin.length) + "○".repeat(4 - pin.length)
        }
        val dialog = AlertDialog.Builder(this).setView(box).create()
        fun problem(text: String) {
            note.text = text
            note.setTextColor(Theme.STAR)
        }
        fun press(key: String) {
            if (key == "⌫") pin = pin.dropLast(1) else if (pin.length < 4) pin += key
            if (pin.length == 4) {
                val typed = pin
                pin = ""
                if (creating && first.isEmpty()) {
                    first = typed
                } else if (creating && first != typed) {
                    first = ""
                    problem("PIN-коды не совпали, придумайте ещё раз")
                } else {
                    val wrong = if (creating) library.createPin(typed) else library.unlock(typed)
                    if (wrong == null) {
                        dialog.dismiss()
                        done()
                        return
                    }
                    problem(wrong)
                }
            }
            show()
        }
        box.addView(title)
        box.addView(note, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply { topMargin = root.dp(4) })
        box.addView(dots)
        var middle: View? = null
        for (line in listOf("123", "456", "789", " 0⌫")) {
            val row = LinearLayout(this)
            for (c in line) {
                val key = if (c == ' ') View(this) else button(this, c.toString()) { press(c.toString()) }
                if (c == '5') middle = key
                row.addView(key, LinearLayout.LayoutParams(root.dp(64), root.dp(40)).apply { setMargins(root.dp(4), root.dp(4), root.dp(4), root.dp(4)) })
            }
            box.addView(row, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT))
        }
        dialog.setOnKeyListener { _, code, event ->
            val digit = digitOf(code)
            val used = digit >= 0 || code == KeyEvent.KEYCODE_DEL
            if (used && event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) press(if (digit >= 0) digit.toString() else "⌫")
            used
        }
        dialog.setOnDismissListener { pinDialog = null }
        pinDialog = dialog
        show()
        dialog.show()
        dialog.window?.setLayout(root.dp(340), WRAP_CONTENT)
        middle?.requestFocus()
    }

    private fun digitOf(code: Int) = when (code) {
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> code - KeyEvent.KEYCODE_0
        in KeyEvent.KEYCODE_NUMPAD_0..KeyEvent.KEYCODE_NUMPAD_9 -> code - KeyEvent.KEYCODE_NUMPAD_0
        else -> -1
    }

    /** Gives the focus to where the work goes on. */
    private fun enter() {
        if (menu.visibility == View.VISIBLE) return
        if (full) {
            overlay.requestFocus()
            return
        }
        val target: View = when (screen) {
            Screen.CHANNELS -> if (channelList.count > 0) channelList else {
                waiting = library.loading
                groupList
            }
            Screen.GUIDE -> guideChannels
            Screen.SOURCES -> sourceList
            Screen.CATALOG -> countryList
            Screen.SETTINGS -> settingList
        }
        target.requestFocus()
    }

    private fun focusTab(): Boolean = (tabs[screen] ?: tabs[Screen.SOURCES])!!.requestFocus()

    private fun headerKey(code: Int, event: KeyEvent): Boolean {
        if (event.action != KeyEvent.ACTION_DOWN || code != KeyEvent.KEYCODE_DPAD_DOWN) return false
        enter()
        return true
    }

    private fun showChannels() {
        groupList.show(library.groups.size, maxOf(0, library.groups.indexOfFirst { it.id == library.group }))
        val row = library.rows.indexOf(playing)
        channelList.show(library.rows.size, if (row >= 0) row else channelList.current)
        showEmpty()
    }

    private fun openGroup(i: Int) {
        waiting = false
        library.showGroup(library.groups[i].id)
        channelList.show(library.rows.size, maxOf(0, library.rows.indexOf(playing)))
        groupList.invalidate()
        searchButton.text = "Поиск"
        showEmpty()
        showInfo()
    }

    private fun showEmpty() {
        emptyText.visibility = if (library.rows.isEmpty()) View.VISIBLE else View.GONE
        emptyText.text = when {
            library.sources.isEmpty() -> "Добавьте плейлист в разделе «Плейлисты»"
            library.search.isNotEmpty() -> "Ничего не найдено"
            library.group == GROUP_FAVORITES -> "Чтобы добавить канал в избранное, удерживайте на нём OK"
            library.group == GROUP_RECENT -> "Здесь будут каналы, которые вы включали"
            library.loading -> "Загружается плейлист…"
            library.error.isNotEmpty() -> library.error
            library.playlistSize > 0 && library.groups.first().count == 0 -> "Каналы этого плейлиста скрыты защитой 18+. Открыть их можно в «Настройках»"
            else -> "Каналов нет"
        }
    }

    private fun channelsLoaded() {
        // Indexes may differ after a refresh; the running channel is found again.
        if (playing >= 0) {
            val index = library.indexOf(playingUid)
            if (index >= 0) playing = index else if (!library.loading) stopPlaying()
        }
        val row = channelList.current
        showChannels()
        if (playing < 0) channelList.show(library.rows.size, row)
        sideList.show(library.rows.size, maxOf(0, library.rows.indexOf(playing)))
        if (screen == Screen.GUIDE) {
            guideChannels.show(library.rows.size)
            showProgrammes()
        }
        resumeUid?.let {
            val index = library.indexOf(it)
            if (index >= 0 && !library.isLocked(index)) {
                resumeUid = null
                play(index)
                openPlayer()
            } else if (library.playlistSize > 0 && !library.loading) {
                resumeUid = null
            }
        }
        if (waiting && !full && screen == Screen.CHANNELS && groupList.isFocused && channelList.count > 0) {
            waiting = false
            channelList.requestFocus()
        }
        showGuide()
    }

    private fun showStatus() {
        status.text = library.error.ifEmpty { if (library.loading && library.playlistSize > 0) "Плейлист обновляется…" else library.epgStatus }
        showEmpty()
        if (screen == Screen.SOURCES) sourceList.show(library.sources.size + 2)
    }

    private fun showGuide() {
        for (list in listOf(channelList, guideChannels, sideList, panelLogo)) list.invalidate()
        if (screen == Screen.GUIDE && !guideList.isFocused) showProgrammes() else showInfo()
    }

    private fun showProgrammes() {
        val index = library.rows.getOrNull(guideChannels.current)
        val now = System.currentTimeMillis()
        programmes = if (index == null) emptyList() else library.programmes(index).filter { it.stop > now - 3 * 3_600_000 }
        guideList.show(programmes.size, maxOf(0, programmes.indexOfFirst { it.stop > now }))
        showInfo()
    }

    private fun titleOf(index: Int): String = (if (index < library.playlistSize) "${index + 1}   " else "") + library.channels[index].name

    private fun showInfo() {
        val list = if (screen == Screen.GUIDE) guideChannels else channelList
        val index = if (screen == Screen.CHANNELS || screen == Screen.GUIDE) library.rows.getOrNull(list.current) else playing.takeIf { it >= 0 }
        if (index == null || index !in library.channels.indices) {
            infoTitle.text = ""
            infoText.text = ""
            return
        }
        infoTitle.text = library.channels[index].name
        if (screen == Screen.GUIDE && guideList.isFocused) {
            programmes.getOrNull(guideList.current)?.let {
                infoText.text = "${dayFormat.format(Date(it.start))}\n${time(it.start)} – ${time(it.stop)}   ${it.title}\n\n${it.description}"
            }
            return
        }
        val now = library.now(index)
        val next = library.programmes(index).filter { it.start >= (now?.stop ?: System.currentTimeMillis()) }.take(3)
        infoText.text = buildString {
            if (now != null) {
                append(time(now.start)).append("  ").append(now.title).append('\n')
                val text = now.description.replace('\n', ' ')
                if (text.isNotEmpty()) append(if (text.length > 170) text.take(170).trimEnd() + "…" else text).append('\n')
            }
            for (p in next) append(time(p.start)).append("  ").append(p.title).append('\n')
        }.trimEnd()
    }

    // Playing

    /** A press on the channel that is already on opens the full player. */
    private fun choose(index: Int) {
        if (index == playing && player.error.isEmpty()) openPlayer() else play(index)
    }

    private fun play(index: Int) {
        resumeUid = null
        playing = index
        playingUid = library.uidOf(index)
        player.play(library.snapshot(index), Net.forChannel(library.isProxied(index)))
        library.markWatched(index)
        for (list in listOf(channelList, guideChannels, sideList)) list.invalidate()
        if (full) showPanel(false)
    }

    private fun stopPlaying() {
        playing = -1
        playingUid = ""
        player.stop()
        for (list in listOf(channelList, guideChannels)) list.invalidate()
        if (full) closePlayer()
    }

    private fun zap(step: Int) {
        val rows = library.rows
        if (rows.isEmpty()) return
        val row = rows.indexOf(playing)
        play(rows[if (row < 0) 0 else (row + step).mod(rows.size)])
    }

    private fun openPlayer() {
        if (playing < 0) return
        full = true
        browser.visibility = View.GONE
        overlay.visibility = View.VISIBLE
        video.layoutParams = FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT)
        message.textSize = 22f
        overlay.requestFocus()
        showPanel(false)
    }

    private fun closePlayer() {
        if (!full) return
        full = false
        main.removeCallbacks(hideAll)
        overlay.visibility = View.GONE
        browser.visibility = View.VISIBLE
        sideList.visibility = View.GONE
        video.layoutParams = previewPlace
        message.textSize = 14f
        openScreen(if (screen == Screen.GUIDE) Screen.GUIDE else Screen.CHANNELS)
    }

    private fun showPlayer() {
        val error = player.error
        val on = player.channel != null
        shutter.visibility = if (!on || error.isNotEmpty() || player.height == 0) View.VISIBLE else View.GONE
        spinner.visibility = if (on && player.buffering && error.isEmpty()) View.VISIBLE else View.GONE
        message.text = error.ifEmpty { if (on) "" else "Выберите канал" }
        val aside = if (full && sideList.visibility == View.VISIBLE) root.dp(SIDE_WIDTH) else 0
        message.setPadding(aside + root.dp(12), 0, root.dp(12), 0)
        surface.keepScreenOn = on && error.isEmpty() && !player.paused
        if (!full) return
        pauseButton.text = if (player.paused) "Продолжить" else "Пауза"
        favoriteButton.text = if (playing >= 0 && library.isFavorite(playing)) "★ В избранном" else "☆ В избранное"
        val (names, current) = player.audioTracks()
        audioButton.visibility = if (names.size > 1) View.VISIBLE else View.GONE
        audioButton.text = "Звук: ${names.getOrNull(current) ?: "—"}"
        subtitleButton.visibility = if (player.hasSubtitles) View.VISIBLE else View.GONE
        subtitleButton.text = if (player.subtitles) "Субтитры: вкл." else "Субтитры: выкл."
        aspectButton.text = "Кадр: ${aspects[aspect].first}"
        panelLogo.show(1, 0)
        if (buttons.hasFocus() && currentFocus?.isShown != true) buttons.getChildAt(0).requestFocus()
    }

    private val aspects = listOf(
        "авто" to AspectRatioFrameLayout.RESIZE_MODE_FIT, "заполнить" to AspectRatioFrameLayout.RESIZE_MODE_ZOOM,
        "растянуть" to AspectRatioFrameLayout.RESIZE_MODE_FILL,
    )
    private var aspect = 0
    private fun applyAspect() {
        frame.resizeMode = aspects[aspect].second
        showPlayer()
    }

    private val hideAll = Runnable {
        if (!full) return@Runnable
        panel.visibility = View.GONE
        sideList.visibility = View.GONE
        if (menu.visibility != View.VISIBLE) overlay.requestFocus()
        showPlayer()
    }

    private fun showPanel(focus: Boolean) {
        if (!full) return
        sideList.visibility = View.GONE
        panel.visibility = View.VISIBLE
        showPlayer()
        if (focus) buttons.getChildAt(0).requestFocus()
        main.removeCallbacks(hideAll)
        main.postDelayed(hideAll, 6000)
    }

    private fun showSide() {
        panel.visibility = View.GONE
        sideList.show(library.rows.size, maxOf(0, library.rows.indexOf(playing)))
        if (sideList.count == 0) return
        sideList.visibility = View.VISIBLE
        showPlayer()
        sideList.requestFocus()
        main.removeCallbacks(hideAll)
        main.postDelayed(hideAll, 12_000)
    }

    private fun hideSide() {
        main.removeCallbacks(hideAll)
        hideAll.run()
    }

    private fun playerKey(code: Int, event: KeyEvent): Boolean {
        if (event.action == KeyEvent.ACTION_UP) return isOk(code)
        when {
            code == KeyEvent.KEYCODE_DPAD_UP -> zap(-1)
            code == KeyEvent.KEYCODE_DPAD_DOWN -> zap(1)
            code == KeyEvent.KEYCODE_DPAD_LEFT -> if (event.repeatCount == 0) showSide()
            code == KeyEvent.KEYCODE_DPAD_RIGHT || isOk(code) -> if (event.repeatCount == 0) showPanel(true)
            code == KeyEvent.KEYCODE_MENU -> if (event.repeatCount == 0) channelMenu(playing)
            else -> return false
        }
        return true
    }

    private fun buttonKey(button: View, code: Int, event: KeyEvent): Boolean {
        if (code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_DPAD_RIGHT) {
            if (event.action == KeyEvent.ACTION_DOWN) {
                val shown = (0 until buttons.childCount).map(buttons::getChildAt).filter { it.visibility == View.VISIBLE }
                val i = shown.indexOf(button) + if (code == KeyEvent.KEYCODE_DPAD_RIGHT) 1 else -1
                shown.getOrNull(i)?.requestFocus()
                main.removeCallbacks(hideAll)
                main.postDelayed(hideAll, 6000)
            }
            return true
        }
        if (code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_DPAD_DOWN) {
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) hideSide()
            return true
        }
        return false
    }

    private var number = ""
    private val dial = Runnable {
        val index = (number.toIntOrNull() ?: 0) - 1
        number = ""
        typed.visibility = View.GONE
        when {
            index !in 0 until library.playlistSize || library.isLocked(index) -> notify("Нет канала с таким номером")
            library.isHidden(index) -> notify("Канал скрыт из списка")
            else -> {
                play(index)
                if (!full && screen == Screen.CHANNELS) showChannels()
            }
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val code = event.keyCode
        val down = event.action == KeyEvent.ACTION_DOWN
        if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE) {
            if (event.action == KeyEvent.ACTION_UP && !event.isCanceled) back()
            return true
        }
        if (menu.visibility == View.VISIBLE) return super.dispatchKeyEvent(event)
        val digit = digitOf(code)
        if (digit >= 0 && (full || screen == Screen.CHANNELS)) {
            if (down && event.repeatCount == 0) {
                number = (number + digit).takeLast(5)
                typed.text = number
                typed.visibility = View.VISIBLE
                main.removeCallbacks(dial)
                main.postDelayed(dial, 1500)
            }
            return true
        }
        when (code) {
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_MEDIA_PLAY, KeyEvent.KEYCODE_MEDIA_PAUSE, KeyEvent.KEYCODE_SPACE -> {
                if (down && event.repeatCount == 0) {
                    player.togglePause()
                    showPanel(false)
                }
                return true
            }
            KeyEvent.KEYCODE_MEDIA_STOP -> {
                if (down) stopPlaying()
                return true
            }
            KeyEvent.KEYCODE_CHANNEL_UP, KeyEvent.KEYCODE_CHANNEL_DOWN, KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_PAGE_DOWN ->
                if (full && !sideList.isShown) {
                    if (down) zap(if (code == KeyEvent.KEYCODE_CHANNEL_UP || code == KeyEvent.KEYCODE_PAGE_DOWN) 1 else -1)
                    return true
                }
        }
        return super.dispatchKeyEvent(event)
    }

    private fun back() {
        when {
            menu.visibility == View.VISIBLE -> closeMenu()
            full && (panel.isShown && buttons.hasFocus() || sideList.isShown) -> hideSide()
            full -> closePlayer()
            screen == Screen.CATALOG && catalogList.isFocused -> countryList.requestFocus()
            screen == Screen.CATALOG -> openScreen(Screen.SOURCES)
            screen == Screen.GUIDE && guideList.isFocused -> guideChannels.requestFocus()
            screen != Screen.CHANNELS -> openScreen(Screen.CHANNELS)
            library.search.isNotEmpty() -> {
                library.showGroup(library.group)
                searchButton.text = "Поиск"
                openScreen(Screen.CHANNELS)
            }
            channelList.isFocused -> groupList.requestFocus()
            else -> openMenu("Выйти из IcheIPTV?", listOf("Выйти" to { finish() }, "Остаться" to {}))
        }
    }

    // Menus and questions

    private fun toggleFavorite(index: Int) {
        if (index < 0) return
        notify(if (library.toggleFavorite(index)) "Добавлено в избранное" else "Убрано из избранного")
        listChanged()
    }

    private fun listChanged() {
        val row = channelList.current
        groupList.show(library.groups.size, maxOf(0, library.groups.indexOfFirst { it.id == library.group }))
        channelList.show(library.rows.size, row)
        sideList.show(library.rows.size)
        if (screen == Screen.GUIDE) {
            guideChannels.show(library.rows.size)
            showProgrammes()
        }
        showEmpty()
        showPlayer()
        showInfo()
        if (!full && channelList.count == 0 && channelList.isFocused) groupList.requestFocus()
    }

    private fun channelMenu(index: Int) {
        if (index !in library.channels.indices) return
        openMenu(library.channels[index].name, buildList {
            add((if (library.isFavorite(index)) "Убрать из избранного" else "Добавить в избранное") to { toggleFavorite(index) })
            if (Net.mode == ProxyMode.SELECTED) add((if (library.isProxied(index)) "Не через прокси" else "Через прокси") to {
                notify(if (library.toggleProxied(index)) "Канал пойдёт через прокси" else "Канал пойдёт напрямую")
                if (index == playing) play(index)
            })
            if (index < library.playlistSize) add((if (library.isHidden(index)) "Вернуть в список" else "Скрыть из списка") to {
                notify(if (library.toggleHidden(index)) "Канал скрыт. Он в группе «Скрытые»" else "Канал снова в списке")
                listChanged()
            })
        })
    }

    private fun sourceMenu(source: Source) = openMenu(source.name, listOf(
        "Обновить" to {
            if (source.id == library.active) library.open(true) else library.activate(source.id)
            notify("Плейлист обновляется")
        },
        "Изменить" to { askSource(source) },
        "Удалить" to {
            openMenu("Удалить плейлист «${source.name}»? Избранные каналы останутся", listOf("Оставить" to {}, "Удалить" to {
                if (source.id == library.active) stopPlaying()
                library.removeSource(source.id)
                openScreen(Screen.SOURCES)
            }))
        },
    ))

    private fun field(context: Context, hint: String, value: String, type: Int) = EditText(context).apply {
        this.hint = hint
        setSingleLine() // before the type: it would show a password
        inputType = InputType.TYPE_CLASS_TEXT or type
        setText(value)
        setSelection(value.length)
    }

    private fun askSource(source: Source?) {
        if (source != null && !source.location.startsWith("http")) {
            notify("Этот список встроенный, менять в нём нечего")
            return
        }
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(22), dp(8), dp(22), 0)
        }
        val uri = InputType.TYPE_TEXT_VARIATION_URI
        val address = field(this, "Ссылка на плейлист M3U или канал VK Live", source?.location.orEmpty(), uri)
        val name = field(this, "Название (необязательно)", source?.name.orEmpty(), InputType.TYPE_TEXT_FLAG_CAP_SENTENCES)
        val epg = field(this, "Телепрограмма XMLTV (необязательно)", source?.epgUrl.orEmpty(), uri)
        val agent = field(this, "User-Agent (только если его требует провайдер)", source?.userAgent.orEmpty(), InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS)
        for (f in listOf(address, name, epg, agent)) box.addView(f)
        val dialog = AlertDialog.Builder(this).setTitle(if (source == null) "Новый плейлист" else "Плейлист").setView(box)
            .setPositiveButton("Сохранить", null).setNegativeButton("Отмена", null).create()
        dialog.show()
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            val before = library.active
            val problem = library.saveSource(source?.id, name.text.toString(), address.text.toString(), epg.text.toString(), agent.text.toString())
            if (problem != null) {
                address.error = problem
                notify(problem)
                address.requestFocus()
                return@setOnClickListener
            }
            dialog.dismiss()
            if (library.active != before || playing >= 0) stopPlaying()
            openScreen(Screen.CHANNELS)
        }
    }

    private fun askSearch() {
        val input = field(this, "Название канала", library.search, 0)
        val box = FrameLayout(this).apply {
            setPadding(dp(22), dp(8), dp(22), 0)
            addView(input)
        }
        val dialog = AlertDialog.Builder(this).setTitle("Поиск канала").setView(box).setPositiveButton("Найти") { _, _ -> find(input.text.toString()) }
            .setNegativeButton("Отмена", null).create()
        input.imeOptions = android.view.inputmethod.EditorInfo.IME_ACTION_SEARCH
        input.setOnEditorActionListener { _, _, _ ->
            dialog.dismiss()
            find(input.text.toString())
            true
        }
        dialog.window?.setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE)
        dialog.show()
    }

    private fun find(text: String) {
        library.showSearch(text)
        searchButton.text = if (library.search.isEmpty()) "Поиск" else "Поиск: ${library.search.take(14)}"
        channelList.show(library.rows.size, 0)
        guideChannels.show(library.rows.size, 0)
        openScreen(if (screen == Screen.GUIDE) Screen.GUIDE else Screen.CHANNELS)
    }

    private fun toggleSubtitles() {
        player.subtitles = !player.subtitles
        library.setSetting("subtitles", player.subtitles.toString())
        showPlayer()
    }

    private val hideToast = Runnable { toast.visibility = View.GONE }
    private fun notify(text: String, ms: Long = 2200) {
        toast.text = text
        toast.visibility = View.VISIBLE
        main.removeCallbacks(hideToast)
        main.postDelayed(hideToast, ms)
    }

    private fun readCatalog(): List<Country> {
        val json = JSONArray(assets.open("catalog.json").use { it.reader().readText() })
        return (0 until json.length()).map(json::getJSONObject).map { c ->
            val lists = c.getJSONArray("lists")
            Country(c.getString("name"), c.getString("code") == "18+", (0 until lists.length()).map(lists::getJSONObject).map {
                CatalogList(it.getString("name"), it.getString("url"), it.optString("epg"), it.optString("note"), it.optInt("channels"))
            })
        }
    }
}
