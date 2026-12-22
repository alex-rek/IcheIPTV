// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable
import android.os.Handler
import android.os.Looper
import android.text.TextPaint
import android.text.TextUtils
import android.util.LruCache
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.widget.TextView
import java.io.File
import java.io.IOException
import java.util.concurrent.LinkedBlockingDeque
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit
import okhttp3.Cache
import okhttp3.Request

object Theme {
    const val BACKGROUND = 0xFF12151B.toInt()
    const val PANEL = 0xFF1A1F28.toInt()
    const val RAISED = 0xFF252C38.toInt()
    const val LINE = 0xFF333C4B.toInt()
    const val ACCENT = 0xFF2F8FD8.toInt()
    const val PLAYING = 0xFF1F4767.toInt()
    const val TEXT = 0xFFF0F3F7.toInt()
    const val DIM = 0xFF9AA6B6.toInt()
    const val STAR = 0xFFFFC83D.toInt()
    const val OVER = 0xE6101318.toInt() // over the picture
}

fun View.dp(value: Number): Int = (value.toFloat() * resources.displayMetrics.density + 0.5f).toInt()

fun isOk(code: Int) = code == KeyEvent.KEYCODE_DPAD_CENTER || code == KeyEvent.KEYCODE_ENTER || code == KeyEvent.KEYCODE_NUMPAD_ENTER ||
    code == KeyEvent.KEYCODE_BUTTON_A

fun label(context: Context, sp: Float, color: Int = Theme.TEXT, bold: Boolean = false) = TextView(context).apply {
    textSize = sp
    setTextColor(color)
    if (bold) typeface = Typeface.DEFAULT_BOLD
    ellipsize = TextUtils.TruncateAt.END
}

fun rounded(view: View, color: Int, stroke: Int = 0) = GradientDrawable().apply {
    setColor(color)
    cornerRadius = view.dp(6).toFloat()
    if (stroke != 0) setStroke(view.dp(2), stroke)
}

fun button(context: Context, text: String, action: () -> Unit) = TextView(context).apply {
    this.text = text
    textSize = 14f
    setTextColor(Theme.TEXT)
    gravity = Gravity.CENTER
    isFocusable = true
    isClickable = true
    setPadding(dp(12), dp(7), dp(12), dp(7))
    background = buttonBackground(this, Theme.RAISED)
    setOnClickListener { action() }
}

fun buttonBackground(view: View, color: Int): Drawable = StateListDrawable().apply {
    addState(intArrayOf(android.R.attr.state_focused), rounded(view, color, Color.WHITE))
    addState(intArrayOf(), rounded(view, color))
}

class Row {
    var title = ""
    var subtitle = ""
    var number = ""
    var logo: String? = null // null: no place for it
    var progress = -1f
    var star = false
    var trailing = ""
    var chosen = false // the open group, the running channel

    fun clear() {
        title = ""
        subtitle = ""
        number = ""
        logo = null
        progress = -1f
        star = false
        trailing = ""
        chosen = false
    }
}

/**
 * A list for the remote. It draws its rows itself and has one focus for all of them, so it stays quick with thousands
 * of channels on a weak box, and holding a key cannot lose the focus.
 */
class RowList(context: Context, rowDp: Int, private val bind: (Int, Row) -> Unit) : View(context) {
    private val rowHeight = dp(rowDp)
    private val gap = dp(3)
    private val row = Row()
    private val box = RectF()
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val border = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(2).toFloat()
        color = Color.WHITE
    }
    private val picture = Paint(Paint.FILTER_BITMAP_FLAG)
    private val large = text(15f, Theme.TEXT)
    private val small = text(12f, Theme.DIM)
    private var scroll = 0
    private var pressed = false
    private var held = false

    var count = 0
        private set
    var current = 0
        private set
    var chosenColor = Theme.PLAYING
    var onOpen: (Int) -> Unit = {}
    var onHold: ((Int) -> Unit)? = null
    var onMove: (Int) -> Unit = {}
    /** A key that leads out of the list; true if it was used. */
    var onEdge: (Int) -> Boolean = { false }

    init {
        isFocusable = true
        isFocusableInTouchMode = true
        defaultFocusHighlightEnabled()
    }

    private fun defaultFocusHighlightEnabled() {
        if (android.os.Build.VERSION.SDK_INT >= 26) defaultFocusHighlightEnabled = false
    }

    private fun text(sp: Float, color: Int) = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = sp * resources.displayMetrics.density * resources.configuration.fontScale
        this.color = color
    }

    fun show(size: Int, position: Int = current) {
        count = size
        current = position.coerceIn(0, maxOf(0, size - 1))
        reveal()
        invalidate()
    }

    fun moveTo(position: Int) {
        if (count == 0) return
        val next = position.coerceIn(0, count - 1)
        if (next == current) return
        current = next
        reveal()
        invalidate()
        onMove(next)
    }

    private fun reveal() {
        // The current row stays near the middle.
        val all = count * rowHeight
        scroll = (current * rowHeight - (height - rowHeight) / 2).coerceIn(0, maxOf(0, all - height))
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) = reveal()

    override fun onFocusChanged(gain: Boolean, direction: Int, previous: android.graphics.Rect?) {
        super.onFocusChanged(gain, direction, previous)
        pressed = false
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        if (count == 0 || height == 0) return
        val first = scroll / rowHeight
        val end = minOf(count, (scroll + height + rowHeight - 1) / rowHeight)
        for (i in first until end) {
            row.clear()
            bind(i, row)
            drawRow(canvas, i, (i * rowHeight - scroll).toFloat())
        }
    }

    private fun drawRow(canvas: Canvas, i: Int, top: Float) {
        val focused = i == current && isFocused
        val pad = dp(9).toFloat()
        box.set(1f, top + gap / 2f, width - 1f, top + rowHeight - gap / 2f)
        val color = if (row.chosen) chosenColor else if (i == current && isFocusable) Theme.RAISED else 0
        val radius = dp(6).toFloat()
        if (color != 0) {
            fill.color = color
            canvas.drawRoundRect(box, radius, radius, fill)
        }
        if (focused) {
            box.inset(border.strokeWidth / 2, border.strokeWidth / 2)
            canvas.drawRoundRect(box, radius, radius, border)
        }
        val middle = top + rowHeight / 2f
        var x = pad
        var right = width - pad
        if (row.number.isNotEmpty()) {
            val place = small.measureText("00000")
            canvas.drawText(row.number, x + place - small.measureText(row.number), middle - (small.ascent() + small.descent()) / 2, small)
            x += place + pad
        }
        row.logo?.let {
            val h = rowHeight * 0.66f
            val w = h * 1.4f
            drawLogo(canvas, it, x, middle - h / 2, w, h)
            x += w + pad
        }
        if (row.star) {
            large.color = Theme.STAR
            right -= large.measureText("★")
            canvas.drawText("★", right, middle - (large.ascent() + large.descent()) / 2, large)
            right -= pad
        }
        if (row.trailing.isNotEmpty()) {
            small.color = if (row.chosen) Theme.TEXT else Theme.DIM
            val shown = TextUtils.ellipsize(row.trailing, small, (right - x) * 0.6f, TextUtils.TruncateAt.END).toString()
            right -= small.measureText(shown)
            canvas.drawText(shown, right, middle - (small.ascent() + small.descent()) / 2, small)
            right -= pad
        }
        small.color = Theme.DIM
        large.color = Theme.TEXT
        val space = maxOf(0f, right - x)
        val title = TextUtils.ellipsize(row.title, large, space, TextUtils.TruncateAt.END)
        if (row.subtitle.isEmpty()) {
            canvas.drawText(title, 0, title.length, x, middle - (large.ascent() + large.descent()) / 2, large)
        } else {
            canvas.drawText(title, 0, title.length, x, middle - dp(2), large)
            val subtitle = TextUtils.ellipsize(row.subtitle, small, space, TextUtils.TruncateAt.END)
            canvas.drawText(subtitle, 0, subtitle.length, x, middle - small.ascent() + dp(1), small)
        }
        if (row.progress >= 0) {
            val y = top + rowHeight - gap / 2f - dp(5)
            fill.color = Theme.LINE
            canvas.drawRect(x, y, right, y + dp(2), fill)
            fill.color = Theme.ACCENT
            canvas.drawRect(x, y, x + (right - x) * row.progress.coerceIn(0f, 1f), y + dp(2), fill)
        }
    }

    private fun drawLogo(canvas: Canvas, url: String, x: Float, y: Float, w: Float, h: Float) {
        box.set(x, y, x + w, y + h)
        fill.color = Theme.LINE
        canvas.drawRoundRect(box, dp(4).toFloat(), dp(4).toFloat(), fill)
        val bitmap = if (url.isEmpty()) null else Logos.get(url) { postInvalidate() }
        if (bitmap == null) {
            val letters = row.title.dropWhile { !it.isLetter() }.ifEmpty { row.title }.filter(Char::isLetterOrDigit).take(2).uppercase()
            small.color = Theme.DIM
            canvas.drawText(letters, x + (w - small.measureText(letters)) / 2, y + h / 2 - (small.ascent() + small.descent()) / 2, small)
            return
        }
        val inner = dp(2)
        val scale = minOf((w - inner * 2) / bitmap.width, (h - inner * 2) / bitmap.height)
        val bw = bitmap.width * scale
        val bh = bitmap.height * scale
        box.set(x + (w - bw) / 2, y + (h - bh) / 2, x + (w + bw) / 2, y + (h + bh) / 2)
        canvas.drawBitmap(bitmap, null, box, picture)
    }

    override fun onKeyDown(code: Int, event: KeyEvent): Boolean {
        val page = maxOf(1, height / rowHeight - 1)
        when {
            code == KeyEvent.KEYCODE_DPAD_DOWN -> if (current < count - 1) moveTo(current + 1) else return event.repeatCount > 0 || onEdge(code)
            code == KeyEvent.KEYCODE_DPAD_UP -> if (current > 0 && count > 0) moveTo(current - 1) else return event.repeatCount > 0 || onEdge(code)
            code == KeyEvent.KEYCODE_PAGE_DOWN || code == KeyEvent.KEYCODE_CHANNEL_DOWN -> moveTo(current + page)
            code == KeyEvent.KEYCODE_PAGE_UP || code == KeyEvent.KEYCODE_CHANNEL_UP -> moveTo(current - page)
            isOk(code) -> {
                if (event.repeatCount == 0) {
                    pressed = true
                    held = false
                } else if (pressed && !held && event.isLongPress || pressed && !held && event.eventTime - event.downTime > 600) {
                    held = true
                    if (count > 0) onHold?.invoke(current)
                }
            }
            code == KeyEvent.KEYCODE_MENU -> if (count > 0 && event.repeatCount == 0) onHold?.invoke(current) ?: return false
            code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_DPAD_RIGHT -> return event.repeatCount > 0 || onEdge(code) || true
            else -> return super.onKeyDown(code, event)
        }
        return true
    }

    override fun onKeyUp(code: Int, event: KeyEvent): Boolean {
        if (!isOk(code)) return super.onKeyUp(code, event)
        // Only a press that began here counts.
        val open = pressed && !held && !event.isCanceled
        pressed = false
        if (open && count > 0) onOpen(current)
        return true
    }

    override fun onTouchEvent(event: MotionEvent): Boolean { // an air mouse
        if (event.action == MotionEvent.ACTION_UP) {
            val i = ((event.y + scroll) / rowHeight).toInt()
            requestFocus()
            if (i in 0 until count) {
                moveTo(i)
                onOpen(i)
            }
            performClick()
        }
        return true
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (event.action != MotionEvent.ACTION_SCROLL) return super.onGenericMotionEvent(event)
        moveTo(current - event.getAxisValue(MotionEvent.AXIS_VSCROLL).toInt())
        return true
    }
}

/** Channel logos: small copies in memory, files in the cache. */
object Logos {
    private val memory = object : LruCache<String, Bitmap>(12 * 1024 * 1024) {
        override fun sizeOf(key: String, value: Bitmap) = value.byteCount
    }
    private val busy = HashSet<String>()
    private val failed = HashSet<String>()
    private val main = Handler(Looper.getMainLooper())
    private val queue = object : LinkedBlockingDeque<Runnable>() {
        override fun poll(): Runnable? = pollLast() // what was asked for last is on the screen now
        override fun take(): Runnable = takeLast()
        override fun poll(timeout: Long, unit: TimeUnit): Runnable? = pollLast(timeout, unit)
    }
    private val pool = ThreadPoolExecutor(3, 3, 5, TimeUnit.SECONDS, queue).apply { allowCoreThreadTimeOut(true) }
    private lateinit var cache: Cache
    private var base: okhttp3.OkHttpClient? = null
    private lateinit var client: okhttp3.OkHttpClient

    fun init(context: Context) {
        if (!::cache.isInitialized) cache = Cache(File(context.cacheDir, "logos"), 30L * 1024 * 1024)
    }

    /** Main thread only. */
    fun get(url: String, ready: () -> Unit): Bitmap? {
        memory.get(url)?.let { return it }
        if (url in failed || !busy.add(url)) return null
        if (base !== Net.lists) { // the proxy was switched
            base = Net.lists
            client = Net.lists.newBuilder().cache(cache).readTimeout(10, TimeUnit.SECONDS).build()
        }
        if (queue.size > 60) (queue.pollFirst() as? Load)?.let { busy.remove(it.url) } // long out of sight
        pool.execute(Load(url, client, ready))
        return null
    }

    private class Load(val url: String, val client: okhttp3.OkHttpClient, val ready: () -> Unit) : Runnable {
        override fun run() {
            val bitmap = try {
                fetch(url, client)
            } catch (_: IOException) {
                null
            } catch (_: IllegalArgumentException) {
                null
            } catch (_: OutOfMemoryError) {
                null
            }
            main.post {
                busy.remove(url)
                if (bitmap == null) failed.add(url) else memory.put(url, bitmap)
                if (bitmap != null) ready()
            }
        }
    }

    private fun fetch(url: String, client: okhttp3.OkHttpClient): Bitmap? {
        val bytes = client.newCall(Request.Builder().url(url).header("User-Agent", USER_AGENT).build()).execute().use {
            if (!it.isSuccessful || it.body.contentLength() > 3_000_000) return null
            it.body.bytes()
        }
        val size = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, size)
        if (size.outWidth <= 0) return null
        var sample = 1
        while (size.outWidth / (sample * 2) >= 110 || size.outHeight / (sample * 2) >= 80) sample *= 2
        return BitmapFactory.decodeByteArray(bytes, 0, bytes.size, BitmapFactory.Options().apply { inSampleSize = sample })
    }
}
