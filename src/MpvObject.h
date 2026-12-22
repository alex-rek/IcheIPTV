// IcheIPTV - IPTV player for Windows and Linux
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QQuickFramebufferObject>
#include <QSet>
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
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged)
    Q_PROPERTY(int bufferPercent READ bufferPercent NOTIFY bufferFillChanged)      // towards resuming playback
    Q_PROPERTY(int bufferedSeconds READ bufferedSeconds NOTIFY bufferFillChanged) // received but not shown yet
    Q_PROPERTY(QSize videoSize READ videoSize NOTIFY videoSizeChanged)
    Q_PROPERTY(bool subtitles READ subtitles WRITE setSubtitles NOTIFY subtitlesChanged) // show them without being asked
    Q_PROPERTY(QVariantMap subtitleTrack READ subtitleTrack NOTIFY subtitleTrackChanged) // the one that is on, or empty
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged) // mpv's track-list

public:
    explicit MpvObject(QQuickItem *parent = nullptr);
    ~MpvObject() override;

    Renderer *createRenderer() const override;

    bool paused() const { return m_paused; }
    bool buffering() const { return m_loading || m_stalled; }
    int bufferPercent() const { return m_bufferPercent; }
    int bufferedSeconds() const { return m_bufferedSeconds; }
    QSize videoSize() const { return m_videoSize; }
    bool subtitles() const { return m_subtitles; }
    void setSubtitles(bool on);
    QVariantMap subtitleTrack() const { return m_subtitleTrack; }
    QVariantList tracks() const { return m_tracks; }

    // pickQuality: read the list of qualities of an HLS channel first and open the best one. The player itself
    // would download pieces of every quality in turn before it starts.
    Q_INVOKABLE void play(const QString &url, const QString &userAgent, const QString &referrer, bool pickQuality,
                          bool viaProxy);
    // Applies to the next play(). waitSeconds: how much to collect before playback resumes after a stall and,
    // with prefill, before it starts at all.
    Q_INVOKABLE void setBuffer(int waitSeconds, bool prefill, int megabytes);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void setOption(const QString &name, const QString &value); // any mpv property

signals:
    void pausedChanged();
    void bufferingChanged();
    void bufferFillChanged();
    void videoSizeChanged();
    void tracksChanged();
    void subtitlesChanged();
    void subtitleTrackChanged(); // also when another channel is opened
    void subtitleText(const QString &text); // what the text subtitles show from now on
    void playbackStarted();
    void playbackRefused(const QString &reason); // the site does not give this channel, trying again is no use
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
    void pickSubtitles();

    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_renderContext = nullptr;
    std::atomic<bool> m_voConfigured{false}; // read by the render thread
    bool m_renderReady = false;
    QStringList m_pendingLoad;
    QTimer m_loadTimer;
    QNetworkAccessManager m_net;
    QNetworkRequest m_masterRequest; // empty address: nothing to look up
    QPointer<QNetworkReply> m_masterReply;
    QUrl m_page;             // the address of its stream is still to be asked for
    bool m_pickQuality = false;
    QSet<QUrl> m_noChoice; // channels already known to have no list of qualities

    void load();
    void loadPage();
    void lookUpQuality();
    void cancelLookup();
    bool m_paused = false;
    bool m_loading = false;
    bool m_stalled = false;
    int m_bufferPercent = 0;
    int m_bufferedSeconds = 0;
    QSize m_videoSize;
    QVariantList m_tracks;
    QVariantMap m_subtitleTrack;
    bool m_subtitles = false;
    std::atomic<bool> m_subtitleShown{false}; // read by the render thread
    bool m_subtitlesPicked = false; // for this channel, by the program or by the user
};
