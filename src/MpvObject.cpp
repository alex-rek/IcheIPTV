// IcheIPTV - IPTV player for Windows and Linux
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
// The rendering part comes from SingeeIcheTV.
#include "MpvObject.h"

#include "Proxy.h"
#include "core/HlsMaster.h"
#include "core/StreamPage.h"

#include <QLocale>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QQuickOpenGLUtils>
#include <QQuickWindow>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {

void *getProcAddress(void *ctx, const char *name)
{
    auto *glctx = static_cast<QOpenGLContext *>(ctx);
    if (!glctx)
        return nullptr;
    return reinterpret_cast<void *>(glctx->getProcAddress(name));
}

} // namespace

class MpvRenderer : public QQuickFramebufferObject::Renderer
{
public:
    explicit MpvRenderer(MpvObject *obj) : m_obj(obj) {}

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override
    {
        // The render context must be created on the render thread with the GL context current.
        if (!m_obj->m_renderContext) {
            mpv_opengl_init_params glInit{getProcAddress, QOpenGLContext::currentContext()};
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
                {MPV_RENDER_PARAM_INVALID, nullptr}};
            if (mpv_render_context_create(&m_obj->m_renderContext, m_obj->m_mpv, params) < 0)
                throw std::runtime_error("failed to initialize mpv GL context");
            mpv_render_context_set_update_callback(m_obj->m_renderContext, MpvObject::onMpvUpdate, m_obj);
        }
        return QQuickFramebufferObject::Renderer::createFramebufferObject(size);
    }

    void render() override
    {
        QOpenGLFramebufferObject *fbo = framebufferObject();
        mpv_opengl_fbo mpfbo{static_cast<int>(fbo->handle()), fbo->width(), fbo->height(), 0};
        int flipY = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &mpfbo},
            {MPV_RENDER_PARAM_FLIP_Y, &flipY},
            {MPV_RENDER_PARAM_INVALID, nullptr}};
        m_obj->window()->beginExternalCommands();
        // Start from Qt Quick's neutral state: scissor, blend, depth, colour mask etc. left over from the scene graph
        // would otherwise leak into mpv's drawing.
        QQuickOpenGLUtils::resetOpenGLState();
        // Qt Quick leaves buffers and pixel-store state bound (effects, glyph caches); that makes
        // mpv's texture uploads fail with INVALID_OPERATION, so start from a clean slate.
        if (QOpenGLFunctions *gl = QOpenGLContext::currentContext()->functions()) {
            gl->glBindBuffer(0x88EC /* GL_PIXEL_UNPACK_BUFFER */, 0);
            gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
            gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            // The rest of the unpack state: Qt's texture uploads may leave any of it set, which corrupts mpv's plane uploads.
            for (const GLenum pname : {GLenum(0x0CF2) /* ROW_LENGTH */, GLenum(0x0CF3) /* SKIP_ROWS */, GLenum(0x0CF4) /* SKIP_PIXELS */,
                                       GLenum(0x806D) /* SKIP_IMAGES */, GLenum(0x806E) /* IMAGE_HEIGHT */})
                gl->glPixelStorei(pname, 0);
            gl->glPixelStorei(0x0D00 /* SWAP_BYTES */, 0);
            gl->glPixelStorei(0x0D01 /* LSB_FIRST */, 0);
            gl->glActiveTexture(GL_TEXTURE0);
            // Qt Quick leaves an error flag (INVALID_OPERATION) set; mpv checks glGetError after creating its textures
            // and would blame itself for it, so drain the queue first.
            for (int i = 0; i < 16 && gl->glGetError() != GL_NO_ERROR; ++i) {}
        }
        // libmpv requires update() after each update callback; it also tells whether a new video frame is ready.
        // Until the video output is configured the pending frame must stay pending: consuming it here while only
        // clearing the target can leave mpv waiting for a render that never comes (video stuck on "loading").
        const bool voReady = m_obj->m_voConfigured.load();
        const uint64_t flags = voReady ? mpv_render_context_update(m_obj->m_renderContext) : 0;
        // Drawing before the video output is configured (between loadfile and the first reconfig) leaves mpv's GL
        // pipeline in a state where the whole playback then comes out black, so until then only clear the target.
        if (voReady) {
            mpv_render_context_render(m_obj->m_renderContext, params);
        } else if (QOpenGLFunctions *gl = QOpenGLContext::currentContext()->functions()) {
            gl->glBindFramebuffer(GL_FRAMEBUFFER, fbo->handle());
            gl->glClearColor(0.f, 0.f, 0.f, 1.f);
            gl->glClear(GL_COLOR_BUFFER_BIT);
        }
        // Self-healing for GL stacks where the planar YUV path renders black (seen on Mesa llvmpipe): when frames keep
        // arriving but the target stays completely dark for several seconds, ask the GUI thread to convert frames to
        // RGBA before upload, which does not trigger it.
        if (m_frameSeenCount >= 0 && m_obj->m_voConfigured.load() && (flags & MPV_RENDER_UPDATE_FRAME)
            && ++m_frameSeenCount % 15 == 0) {
            int lit = 0;
            const int needed = m_obj->m_subtitleShown ? 6 : 1; // letters are bright even over a black picture
            if (QOpenGLFunctions *gl = QOpenGLContext::currentContext()->functions()) {
                gl->glBindFramebuffer(GL_FRAMEBUFFER, fbo->handle());
                for (int yi = 1; yi < 8 && lit < needed; ++yi)
                    for (int xi = 1; xi < 8 && lit < needed; ++xi) {
                        unsigned char px[4] = {0, 0, 0, 0};
                        gl->glReadPixels(fbo->width() * xi / 8, fbo->height() * yi / 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
                        lit += px[0] + px[1] + px[2] > 24 ? 1 : 0;
                    }
            }
            m_darkStreak = lit >= needed ? 0 : m_darkStreak + 1;
            if (m_darkStreak >= 6) {
                m_frameSeenCount = -1; // only once per renderer
                QMetaObject::invokeMethod(m_obj, "onBlackOutput", Qt::QueuedConnection);
            }
        }
        m_obj->window()->endExternalCommands();
        QQuickOpenGLUtils::resetOpenGLState();
        // Only now may a file be loaded: when mpv's first render call already coincides with the first video frame,
        // the picture can come out black for the whole playback.
        if (!m_renderedOnce) {
            m_renderedOnce = true;
            QMetaObject::invokeMethod(m_obj, "onRenderContextReady", Qt::QueuedConnection);
        }
    }

private:
    MpvObject *m_obj;
    bool m_renderedOnce = false;
    int m_frameSeenCount = 0; // video frames rendered; -1 once the black-output workaround has been requested
    int m_darkStreak = 0;
};

MpvObject::MpvObject(QQuickItem *parent) : QQuickFramebufferObject(parent)
{
    m_mpv = mpv_create();
    if (!m_mpv)
        throw std::runtime_error("could not create mpv context");

    const auto set = [this](const char *name, const char *value) { mpv_set_option_string(m_mpv, name, value); };
    set("terminal", "no");
    set("vo", "libmpv");
    set("ytdl", "no");
    set("load-scripts", "no");
    set("sub-auto", "no");
    set("audio-file-auto", "no");
    // Plain text, so that the user's colour, background and position apply to every kind of text subtitles.
    set("sub-ass-override", "strip");
    // With subtitles on: the system's language if there is a choice, otherwise any.
    const QLocale::Language language = QLocale::system().language();
    set("slang", QStringList{QLocale::languageToCode(language, QLocale::ISO639Part1), QLocale::languageToCode(language, QLocale::ISO639Part2T),
                             QLocale::languageToCode(language, QLocale::ISO639Part2B)}.join(u',').toUtf8().constData());
    set("subs-with-matching-audio", "yes");
    set("subs-fallback", "yes");
    set("user-agent", "IcheIPTV/" ICHEIPTV_VERSION);
    set("hwdec", "auto-safe");
    set("deinterlace", "auto"); // broadcast channels are often interlaced
    set("cache", "yes");
    set("demuxer-max-back-bytes", "16MiB"); // live channels are hardly ever rewound; see setBuffer() for the rest
    set("network-timeout", "15");
    set("stream-lavf-o", "reconnect=1,reconnect_streamed=1,reconnect_delay_max=5");
    // Debug aids: ICHEIPTV_MPV_LOG=/path/to/file, ICHEIPTV_MPV_OPTS="key=value,key=value".
    // The log contains stream addresses, which may include a login.
    const QByteArray logPath = qgetenv("ICHEIPTV_MPV_LOG");
    if (!logPath.isEmpty()) {
        set("log-file", logPath.constData());
        set("msg-level", "all=v");
    }
    for (const QByteArray &pair : qgetenv("ICHEIPTV_MPV_OPTS").split(',')) {
        const qsizetype eq = pair.indexOf('=');
        if (eq > 0)
            set(pair.left(eq).constData(), pair.mid(eq + 1).constData());
    }

    if (mpv_initialize(m_mpv) < 0)
        throw std::runtime_error("could not initialize mpv");

    mpv_observe_property(m_mpv, 0, "vo-configured", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "cache-buffering-state", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "demuxer-cache-duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "width", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "height", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(m_mpv, 0, "sub-text", MPV_FORMAT_STRING);

    // In this order: mpv calls back once and then stays silent until the events are read, so a wakeup that
    // arrives before the connection exists would leave the player deaf for good.
    connect(this, &MpvObject::mpvEvents, this, &MpvObject::handleMpvEvents, Qt::QueuedConnection);
    mpv_set_wakeup_callback(m_mpv, MpvObject::onMpvWakeup, this);

    m_loadTimer.setSingleShot(true);
    connect(&m_loadTimer, &QTimer::timeout, this, &MpvObject::load);
    m_net.setTransferTimeout(5000);
}

MpvObject::~MpvObject()
{
    cancelLookup();
    if (m_renderContext)
        mpv_render_context_free(m_renderContext);
    mpv_terminate_destroy(m_mpv);
}

QQuickFramebufferObject::Renderer *MpvObject::createRenderer() const
{
    window()->setPersistentGraphics(true);
    window()->setPersistentSceneGraph(true);
    return new MpvRenderer(const_cast<MpvObject *>(this));
}

void MpvObject::onMpvUpdate(void *ctx)
{
    QMetaObject::invokeMethod(static_cast<MpvObject *>(ctx), "doUpdate", Qt::QueuedConnection);
}

void MpvObject::onMpvWakeup(void *ctx)
{
    emit static_cast<MpvObject *>(ctx)->mpvEvents();
}

void MpvObject::doUpdate()
{
    update();
}

void MpvObject::handleMpvEvents()
{
    for (;;) {
        const mpv_event *ev = mpv_wait_event(m_mpv, 0);
        if (ev->event_id == MPV_EVENT_NONE)
            break;
        if (ev->event_id == MPV_EVENT_VIDEO_RECONFIG) {
            update();
        } else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            setLoading(false);
            pickSubtitles();
            emit playbackStarted();
        } else if (ev->event_id == MPV_EVENT_END_FILE) {
            const int reason = static_cast<mpv_event_end_file *>(ev->data)->reason;
            // Anything still pending means this is the end of the previous channel.
            if (m_pendingLoad.isEmpty() && (reason == MPV_END_FILE_REASON_EOF || reason == MPV_END_FILE_REASON_ERROR)) {
                setLoading(false);
                emit playbackFailed();
            }
        } else if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            handleProperty(static_cast<mpv_event_property *>(ev->data));
        }
    }
}

void MpvObject::handleProperty(const mpv_event_property *prop)
{
    const QByteArrayView name(prop->name);
    if (prop->format == MPV_FORMAT_FLAG) {
        const bool on = *static_cast<int *>(prop->data) != 0;
        if (name == "vo-configured") {
            m_voConfigured = on;
            update(); // draw the first frame as soon as the output is ready
        } else if (name == "pause") {
            m_paused = on;
            emit pausedChanged();
        } else if (name == "paused-for-cache") {
            m_stalled = on;
            emit bufferingChanged();
        }
    } else if (name == "cache-buffering-state" || name == "demuxer-cache-duration") {
        int &field = name == "cache-buffering-state" ? m_bufferPercent : m_bufferedSeconds;
        const int value = prop->format == MPV_FORMAT_INT64 ? static_cast<int>(*static_cast<int64_t *>(prop->data))
            : prop->format == MPV_FORMAT_DOUBLE ? static_cast<int>(*static_cast<double *>(prop->data)) : 0;
        if (field != value) {
            field = value;
            emit bufferFillChanged();
        }
    } else if (name == "width" || name == "height") {
        const int value = prop->format == MPV_FORMAT_INT64 ? static_cast<int>(*static_cast<int64_t *>(prop->data)) : 0;
        (name == "width" ? m_videoSize.rwidth() : m_videoSize.rheight()) = value;
        emit videoSizeChanged();
    } else if (name == "sub-text") {
        emit subtitleText(prop->format == MPV_FORMAT_STRING ? QString::fromUtf8(*static_cast<char **>(prop->data)) : QString());
    } else if (prop->format == MPV_FORMAT_NODE && name == "track-list") {
        m_tracks.clear();
        const auto *list = static_cast<mpv_node *>(prop->data);
        for (int i = 0; list->format == MPV_FORMAT_NODE_ARRAY && i < list->u.list->num; ++i) {
            const mpv_node &item = list->u.list->values[i];
            if (item.format != MPV_FORMAT_NODE_MAP)
                continue;
            QVariantMap track;
            for (int k = 0; k < item.u.list->num; ++k) {
                const mpv_node &v = item.u.list->values[k];
                const QString key = QString::fromUtf8(item.u.list->keys[k]);
                if (v.format == MPV_FORMAT_STRING)
                    track.insert(key, QString::fromUtf8(v.u.string));
                else if (v.format == MPV_FORMAT_INT64)
                    track.insert(key, static_cast<qlonglong>(v.u.int64));
                else if (v.format == MPV_FORMAT_FLAG)
                    track.insert(key, v.u.flag != 0);
            }
            m_tracks.append(track);
        }
        const auto shown = std::find_if(m_tracks.cbegin(), m_tracks.cend(), [](const QVariant &item) {
            const QVariantMap track = item.toMap();
            return track.value(QStringLiteral("type")) == QLatin1String("sub") && track.value(QStringLiteral("selected")).toBool();
        });
        m_subtitleShown = shown != m_tracks.cend();
        emit tracksChanged();
        const QVariantMap track = m_subtitleShown ? shown->toMap() : QVariantMap();
        // The list is sent again whenever any detail of any track changes.
        const auto same = [&](const QString &key) { return track.value(key) == m_subtitleTrack.value(key); };
        if (!same(QStringLiteral("id")) || !same(QStringLiteral("codec")) || !same(QStringLiteral("lang"))) {
            m_subtitleTrack = track;
            emit subtitleTrackChanged();
        }
        pickSubtitles();
    }
}

void MpvObject::setSubtitles(bool on)
{
    if (m_subtitles == on)
        return;
    m_subtitles = on;
    emit subtitlesChanged();
    if (on) {
        m_subtitlesPicked = false;
        pickSubtitles();
    } else {
        setOption(QStringLiteral("sid"), QStringLiteral("no"));
    }
}

// mpv itself chooses when it opens a channel. But closed captions, usual on American channels, become a track only
// after the start.
void MpvObject::pickSubtitles()
{
    if (!m_subtitles || m_subtitlesPicked || m_loading)
        return;
    QString first;
    for (const QVariant &item : std::as_const(m_tracks)) {
        const QVariantMap track = item.toMap();
        if (track.value(QStringLiteral("type")) != QLatin1String("sub"))
            continue;
        if (track.value(QStringLiteral("selected")).toBool()) {
            m_subtitlesPicked = true;
            return;
        }
        if (first.isEmpty())
            first = track.value(QStringLiteral("id")).toString();
    }
    if (!first.isEmpty())
        setOption(QStringLiteral("sid"), first);
}

void MpvObject::setLoading(bool loading)
{
    if (m_loading == loading)
        return;
    m_loading = loading;
    emit bufferingChanged();
}

void MpvObject::command(const QStringList &args)
{
    if (args.isEmpty())
        return;
    QList<QByteArray> raw;
    for (const QString &a : args)
        raw.append(a.toUtf8());
    QList<const char *> argv;
    for (const QByteArray &a : std::as_const(raw))
        argv.append(a.constData());
    argv.append(nullptr);
    mpv_command_async(m_mpv, 0, argv.data());
}

void MpvObject::play(const QString &url, const QString &channelAgent, const QString &referrer, bool pickQuality,
                     bool viaProxy)
{
    cancelLookup();
    const Proxy *proxy = Proxy::instance();
    m_net.setProxy(viaProxy && !bypassesProxy(QUrl(url).host()) ? proxy->server() : QNetworkProxy(QNetworkProxy::NoProxy));
    m_subtitlesPicked = false;
    const bool page = !pageStreamRequest(QUrl(url)).isEmpty();
    // VK signs the stream for the program that asked, and turns a browser's name away.
    const QString userAgent = !vkLiveChannel(QUrl(url)).isEmpty() ? QStringLiteral("IcheIPTV/" ICHEIPTV_VERSION) : channelAgent;
    // "%length%value" needs no escaping, whatever the value contains.
    const auto opt = [](const char *key, const QString &value) {
        return QStringLiteral("%1=%%2%%3").arg(QLatin1String(key), QString::number(value.toUtf8().size()), value);
    };
    // Per-file options: the track choice of the previous channel means nothing on this one.
    QStringList options{QStringLiteral("aid=auto"), m_subtitles ? QStringLiteral("sid=auto") : QStringLiteral("sid=no"), QStringLiteral("pause=no"),
                        opt("http-proxy", viaProxy ? proxy->playerAddress() : QString())};
#ifndef Q_OS_WIN
    // FFmpeg 7 of Debian takes the end of every playlist for a broken connection and asks for it again and again, so
    // many HLS channels never start. HLS repeats lost pieces by itself.
    if (QUrl(url).path().endsWith(QLatin1String(".m3u8"), Qt::CaseInsensitive) || page)
        options << opt("stream-lavf-o", QStringLiteral("reconnect=0"));
#endif
    if (!userAgent.isEmpty())
        options << opt("user-agent", userAgent);
    if (!referrer.isEmpty())
        options << opt("referrer", referrer);
    m_pendingLoad = {QStringLiteral("loadfile"), url, QStringLiteral("replace"), QStringLiteral("-1"), options.join(u',')};
    m_pickQuality = pickQuality;
    m_page = page ? QUrl(url) : QUrl();
    m_masterRequest.setHeader(QNetworkRequest::UserAgentHeader,
                              userAgent.isEmpty() ? QStringLiteral("IcheIPTV/" ICHEIPTV_VERSION) : userAgent);
    m_masterRequest.setRawHeader("Referer", referrer.toUtf8());
    lookUpQuality();
    setLoading(true);

    // mpv's video output fails for good when a file is loaded before the render context exists, so wait for it.
    if (!m_renderReady)
        return;
    command({QStringLiteral("stop")});
#ifdef Q_OS_WIN
    m_loadTimer.start(120); // also skips the channels passed over while zapping quickly
#else
    m_loadTimer.start(300); // Mesa's software renderer needs the old output to settle, or the picture is broken
#endif
}

// Asks for the list of qualities first, if the pending address may have one.
void MpvObject::lookUpQuality()
{
    const QUrl address(m_pendingLoad.value(1));
    if (m_pickQuality && !m_noChoice.contains(address) && address.scheme().startsWith(QLatin1String("http"))
        && address.path().endsWith(QLatin1String(".m3u8"), Qt::CaseInsensitive))
        m_masterRequest.setUrl(address);
}

// A page stands for the channel, and the address of the stream is new every time.
void MpvObject::loadPage()
{
    const QUrl page = std::exchange(m_page, QUrl());
    QNetworkRequest request = m_masterRequest;
    request.setUrl(pageStreamRequest(page));
    QNetworkReply *reply = m_net.get(request);
    m_masterReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, page]() {
        m_masterReply = nullptr;
        reply->deleteLater();
        const PageStream stream = parsePageStream(page, reply->readAll());
        if (!stream.url.isEmpty()) {
            m_pendingLoad[1] = stream.url.toString(QUrl::FullyEncoded);
            if (m_pickQuality) // the path does not always end like that of a playlist
                m_masterRequest.setUrl(stream.url);
            load();
            return;
        }
        m_pendingLoad.clear();
        setLoading(false);
        if (stream.refusal.isEmpty())
            emit playbackFailed();
        else
            emit playbackRefused(stream.refusal);
    });
}

void MpvObject::cancelLookup()
{
    m_page.clear();
    m_masterRequest = QNetworkRequest();
    if (m_masterReply) {
        m_masterReply->disconnect(this);
        m_masterReply->abort();
        m_masterReply->deleteLater();
        m_masterReply = nullptr;
    }
}

void MpvObject::load()
{
    if (!m_page.isEmpty()) {
        loadPage();
        return;
    }
    if (m_masterRequest.url().isEmpty()) {
        command(std::exchange(m_pendingLoad, {}));
        return;
    }
    QNetworkReply *reply = m_net.get(std::exchange(m_masterRequest, QNetworkRequest()));
    m_masterReply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [reply]() {
        if (reply->bytesAvailable() > 512 * 1024) // not a playlist but the stream itself
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        m_masterReply = nullptr;
        reply->deleteLater();
        // After any failure the player gets the original address and reports the error itself.
        if (reply->error() == QNetworkReply::NoError) {
            const QUrl best = bestHlsVariant(reply->readAll(), reply->url());
            if (best.isEmpty())
                m_noChoice.insert(QUrl(m_pendingLoad[1]));
            else
                m_pendingLoad[1] = best.toString(QUrl::FullyEncoded);
        }
        command(std::exchange(m_pendingLoad, {}));
    });
}

void MpvObject::onRenderContextReady()
{
    m_renderReady = true;
    if (!m_pendingLoad.isEmpty())
#ifdef Q_OS_WIN
        m_loadTimer.start(0);
#else
        m_loadTimer.start(1000); // the same renderer shows black if the program begins with a channel
#endif
}

void MpvObject::onBlackOutput()
{
    qWarning("MpvObject: the video renders black although frames arrive; converting frames to RGBA as a workaround");
    command({QStringLiteral("vf"), QStringLiteral("set"), QStringLiteral("format=rgba")});
}

void MpvObject::setBuffer(int waitSeconds, bool prefill, int megabytes)
{
    setOption(QStringLiteral("cache-pause-wait"), QString::number(waitSeconds));
    setOption(QStringLiteral("cache-pause-initial"), prefill ? QStringLiteral("yes") : QStringLiteral("no"));
    setOption(QStringLiteral("demuxer-max-bytes"), QStringLiteral("%1MiB").arg(megabytes));
}

void MpvObject::stop()
{
    m_loadTimer.stop();
    cancelLookup();
    m_pendingLoad.clear();
    setLoading(false);
    command({QStringLiteral("stop")});
}

void MpvObject::togglePause()
{
    command({QStringLiteral("cycle"), QStringLiteral("pause")});
}

void MpvObject::setOption(const QString &name, const QString &value)
{
    if (name == QLatin1String("sid"))
        m_subtitlesPicked = true;
    command({QStringLiteral("set"), name, value});
}
