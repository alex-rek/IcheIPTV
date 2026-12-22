// SPDX-License-Identifier: GPL-3.0-or-later
package app.icheiptv

import android.content.Context
import android.os.Handler
import android.os.Looper
import androidx.core.content.edit
import app.icheiptv.core.isHomeHost
import java.io.IOException
import java.net.Authenticator
import java.net.InetSocketAddress
import java.net.PasswordAuthentication
import java.net.Proxy
import java.net.ProxySelector
import java.net.SocketAddress
import java.net.SocketTimeoutException
import java.net.URI
import java.net.UnknownHostException
import java.util.concurrent.TimeUnit
import okhttp3.Call
import okhttp3.Callback
import okhttp3.ConnectionPool
import okhttp3.Credentials
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response

val USER_AGENT = "IcheIPTV/" + BuildConfig.VERSION_NAME

enum class ProxyMode(val title: String) { OFF("выключен"), ALL("для всех"), SELECTED("для выбранных каналов") }

class ProxyServer(val socks: Boolean, val host: String, val port: Int, val user: String, val password: String)

/** The connections of the program, with the user's proxy or without it. */
object Net {
    private val direct = OkHttpClient.Builder().connectTimeout(12, TimeUnit.SECONDS).readTimeout(25, TimeUnit.SECONDS).build()
    @Volatile private var proxied = direct

    var mode = ProxyMode.OFF
        private set
    var server = ProxyServer(false, "", 0, "", "")
        private set

    /** For playlists, guides, logos and updates. */
    @Volatile var lists: OkHttpClient = direct
        private set

    fun forChannel(marked: Boolean): OkHttpClient =
        if (mode == ProxyMode.ALL || mode == ProxyMode.SELECTED && marked) proxied else direct

    private fun prefs(context: Context) = context.getSharedPreferences("proxy", Context.MODE_PRIVATE)

    fun init(context: Context) {
        val p = prefs(context)
        server = ProxyServer(p.getBoolean("socks", false), p.getString("host", "")!!, p.getInt("port", 0), p.getString("user", "")!!, p.getString("password", "")!!)
        mode = ProxyMode.entries.find { it.name == p.getString("mode", "") } ?: ProxyMode.OFF
        apply()
    }

    fun setMode(context: Context, value: ProxyMode) {
        mode = value
        prefs(context).edit { putString("mode", value.name) }
        apply()
    }

    /** Returns what is wrong, or null. */
    fun save(context: Context, socks: Boolean, host: String, port: String, user: String, password: String): String? {
        var name = host.trim().substringAfter("://").trimEnd('/') // it may be pasted together with the scheme
        var number = port.trim().toIntOrNull() ?: 0
        if (name.count { it == ':' } == 1) {
            if (number == 0) number = name.substringAfter(':').toIntOrNull() ?: 0
            name = name.substringBefore(':')
        }
        if (name.isEmpty() || name.any { it in " /@" }) return "Укажите адрес прокси-сервера, например proxy.example.com"
        if (number !in 1..65535) return "Укажите порт от 1 до 65535"
        server = ProxyServer(socks, name, number, user.trim(), password)
        prefs(context).edit {
            putBoolean("socks", socks).putString("host", name).putInt("port", number).putString("user", server.user).putString("password", password)
        }
        apply()
        return null
    }

    private fun apply() {
        proxied = through(server)
        lists = if (mode == ProxyMode.ALL) proxied else direct
        // Java asks this one for the login of a SOCKS server; nobody else gets it.
        val s = server
        Authenticator.setDefault(if (!s.socks || s.user.isEmpty()) null else object : Authenticator() {
            override fun getPasswordAuthentication(): PasswordAuthentication? =
                if (requestingHost == s.host && requestingPort == s.port) PasswordAuthentication(s.user, s.password.toCharArray()) else null
        })
    }

    private fun through(s: ProxyServer): OkHttpClient {
        val proxy = if (s.host.isEmpty()) null
        else Proxy(if (s.socks) Proxy.Type.SOCKS else Proxy.Type.HTTP, InetSocketAddress.createUnresolved(s.host, s.port))
        val builder = direct.newBuilder().proxySelector(object : ProxySelector() {
            override fun select(uri: URI): List<Proxy> = when {
                isHomeHost(uri.host.orEmpty()) -> listOf(Proxy.NO_PROXY)
                proxy == null -> throw IllegalArgumentException("no proxy") // never quietly around it
                else -> listOf(proxy)
            }

            override fun connectFailed(uri: URI?, address: SocketAddress?, e: IOException?) = Unit
        })
        if (!s.socks && s.user.isNotEmpty()) builder.proxyAuthenticator { _, reply ->
            if (reply.request.header("Proxy-Authorization") != null) null // it was not accepted
            else reply.request.newBuilder().header("Proxy-Authorization", Credentials.basic(s.user, s.password, Charsets.UTF_8)).build()
        }
        return builder.build()
    }

    /** Any answer of the site means that the proxy let the request through. */
    fun test(done: (String) -> Unit) {
        val main = Handler(Looper.getMainLooper())
        // A connection made earlier would prove nothing.
        val client = proxied.newBuilder().connectionPool(ConnectionPool()).callTimeout(20, TimeUnit.SECONDS).build()
        client.newCall(Request.Builder().url("https://iptv-org.github.io/iptv/").head().header("User-Agent", USER_AGENT).build()).enqueue(object : Callback {
            override fun onFailure(call: Call, e: IOException) {
                main.post { done(proxyProblem(e) ?: "нет соединения, проверьте адрес, порт и тип") }
            }

            override fun onResponse(call: Call, response: Response) {
                response.close()
                main.post { done(if (response.code == 407) LOGIN else "работает") }
            }
        })
    }

    private const val LOGIN = "прокси не принял логин или пароль"

    private fun proxyProblem(e: IOException): String? {
        val text = generateSequence<Throwable>(e) { it.cause }.take(4).joinToString(" ") { it.message.orEmpty() }.lowercase()
        return when {
            "authenticat" in text -> LOGIN
            e is UnknownHostException -> "прокси-сервер не найден"
            e is SocketTimeoutException || "timeout" in text -> "прокси-сервер не отвечает"
            "refused" in text || "failed to connect" in text -> "прокси-сервер не принимает соединение"
            else -> null
        }
    }

    /** What went wrong with a playlist, when it was the proxy. */
    fun listProblem(e: IOException): String? = if (mode == ProxyMode.ALL) proxyProblem(e) else null
}
