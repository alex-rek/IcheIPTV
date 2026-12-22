// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageInstaller
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.core.content.ContextCompat
import androidx.core.content.IntentCompat
import app.icheiptv.core.Release
import app.icheiptv.core.isNewer
import app.icheiptv.core.newestRelease
import java.io.File
import java.io.IOException
import java.security.MessageDigest
import java.util.concurrent.Executors
import okhttp3.Request
import org.json.JSONException

private const val RELEASES = "https://api.github.com/repos/alex-rek/IcheIPTV/releases?per_page=30"

/** New versions from GitHub. Android itself refuses a file that is not signed with the same key. Main thread only. */
class Updater(private val context: Context, private val onChange: () -> Unit) {
    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor()
    private val action = context.packageName + ".INSTALL"

    var found: Release? = null
        private set
    var busy = false
        private set
    var status = "установлена ${BuildConfig.VERSION_NAME}"
        private set

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) {
            when (intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
                PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                    set(false, "подтвердите установку")
                    IntentCompat.getParcelableExtra(intent, Intent.EXTRA_INTENT, Intent::class.java)
                        ?.let { context.startActivity(it.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }
                }
                PackageInstaller.STATUS_SUCCESS -> set(false, "установлено")
                PackageInstaller.STATUS_FAILURE_ABORTED -> set(false, "установка отменена")
                PackageInstaller.STATUS_FAILURE_STORAGE -> set(false, "не хватает места")
                PackageInstaller.STATUS_FAILURE_CONFLICT, PackageInstaller.STATUS_FAILURE_INCOMPATIBLE ->
                    set(false, "эта версия не подходит к установленной")
                else -> set(false, "не удалось установить")
            }
        }
    }

    init {
        ContextCompat.registerReceiver(context, receiver, IntentFilter(action), ContextCompat.RECEIVER_NOT_EXPORTED)
    }

    fun close() {
        context.unregisterReceiver(receiver)
        main.removeCallbacksAndMessages(null)
        worker.shutdownNow()
    }

    private fun set(working: Boolean, text: String) {
        busy = working
        status = text
        onChange()
    }

    /** done(true) when there is a new version, false when there is none; nothing after a failure. */
    fun check(done: (Boolean) -> Unit = {}) {
        if (busy) return
        set(true, "проверяю…")
        worker.execute {
            var release: Release? = null
            val problem = try {
                val request = Request.Builder().url(RELEASES).header("User-Agent", USER_AGENT).header("Accept", "application/vnd.github+json").build()
                Net.lists.newCall(request).execute().use {
                    if (it.isSuccessful) release = newestRelease(it.body.string())
                    if (it.isSuccessful) null else "GitHub ответил ошибкой ${it.code}"
                }
            } catch (e: IOException) {
                Net.listProblem(e) ?: "нет связи с GitHub"
            } catch (_: JSONException) {
                "GitHub прислал непонятный ответ"
            }
            main.post {
                if (problem != null) {
                    set(false, problem)
                    return@post
                }
                found = release?.takeIf { isNewer(it.version, BuildConfig.VERSION_NAME) }
                set(false, found?.let { "доступна ${it.version}" } ?: "${BuildConfig.VERSION_NAME}, новее нет")
                done(found != null)
            }
        }
    }

    fun install() {
        val release = found ?: return
        if (busy) return
        set(true, "скачивается…")
        worker.execute {
            val file = File(context.cacheDir, "update.apk")
            val problem = try {
                download(release, file) ?: run {
                    commit(file)
                    null
                }
            } catch (e: IOException) {
                Net.listProblem(e) ?: "не удалось скачать"
            } catch (_: SecurityException) {
                "система не разрешила установку"
            } finally {
                file.delete()
            }
            if (problem != null) main.post { set(false, problem) }
        }
    }

    private fun download(release: Release, to: File): String? {
        val sum = MessageDigest.getInstance("SHA-256")
        var total = 0L
        Net.lists.newCall(Request.Builder().url(release.url).header("User-Agent", USER_AGENT).build()).execute().use { reply ->
            if (!reply.isSuccessful) return "GitHub ответил ошибкой ${reply.code}"
            to.outputStream().use { out ->
                val input = reply.body.byteStream()
                val buffer = ByteArray(64 * 1024)
                var shown = 0L
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    total += n
                    if (total > release.size) break
                    sum.update(buffer, 0, n)
                    out.write(buffer, 0, n)
                    val percent = total * 100 / release.size
                    if (percent >= shown + 5) {
                        shown = percent
                        main.post { if (busy) set(true, "скачивается $percent%") }
                    }
                }
            }
        }
        val digest = sum.digest().joinToString("") { "%02x".format(it) }
        return if (total == release.size && digest == release.sha256) null else "файл скачался с ошибкой, попробуйте ещё раз"
    }

    private fun commit(file: File) {
        val installer = context.packageManager.packageInstaller
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL)
        params.setAppPackageName(context.packageName)
        params.setSize(file.length())
        val id = installer.createSession(params)
        try {
            installer.openSession(id).use { session ->
                session.openWrite("app", 0, file.length()).use { out ->
                    file.inputStream().use { it.copyTo(out) }
                    session.fsync(out)
                }
                // The system adds the answer to the intent, so it has to be mutable; it goes to this program only.
                val flags = PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
                val answer = PendingIntent.getBroadcast(context, id, Intent(action).setPackage(context.packageName), flags)
                session.commit(answer.intentSender)
            }
        } catch (e: IOException) {
            installer.abandonSession(id)
            throw e
        }
    }
}
