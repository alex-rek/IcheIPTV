// IcheIPTV - IPTV player for Windows and Linux
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QQuickFramebufferObject>
#include <QSize>
#include <QTimer>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <atomic>

class MpvRenderer;

// QML item that shows a live stream through libmpv's OpenGL render API.
class MpvObject : public QQuickFramebufferObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY mutedChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged)
    Q_PROPERTY(QSize videoSize READ videoSize NOTIFY videoSizeChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged) // mpv's track-list

public:
    explicit MpvObject(QQuickItem *parent = nullptr);
    ~MpvObject() override;

    Renderer *createRenderer() const override;

    bool paused() const { return m_paused; }
    bool muted() const { return m_muted; }
    double volume() const { return m_volume; }
    bool buffering() const { return m_loading || m_stalled; }
    QSize videoSize() const { return m_videoSize; }
    QVariantList tracks() const { return m_tracks; }

    Q_INVOKABLE void play(const QString &url, const QString &userAgent, const QString &referrer);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void toggleMute();
    void setVolume(double volume);
    Q_INVOKABLE void setOption(const QString &name, const QString &value); // any mpv property

signals:
    void pausedChanged();
    void mutedChanged();
    void volumeChanged();
    void bufferingChanged();
    void videoSizeChanged();
    void tracksChanged();
    void playbackStarted();
    void playbackFailed(); // the stream could not be opened, broke off or ended
    void mpvEvents();

private slots:
    void doUpdate();
    void onRenderContextReady();
    void onBlackOutput();
    void handleMpvEvents();

private:
    friend class MpvRenderer;
    static void onMpvUpdate(void *ctx);
    static void onMpvWakeup(void *ctx);

    void command(const QStringList &args);
    void handleProperty(const mpv_event_property *prop);
    void setLoading(bool loading);

    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_renderContext = nullptr;
    std::atomic<bool> m_voConfigured{false}; // read by the render thread
    bool m_renderReady = false;
    QStringList m_pendingLoad;
    QTimer m_loadTimer;
    bool m_paused = false;
    bool m_muted = false;
    bool m_loading = false;
    bool m_stalled = false;
    double m_volume = 100.0;
    QSize m_videoSize;
    QVariantList m_tracks;
};
