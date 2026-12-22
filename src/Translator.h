// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/SentenceBuilder.h"

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QQmlEngine>
#include <QQueue>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

// Translates English text subtitles into Russian on this computer. The engine is a separate program next to
// IcheIPTV (see translator/), the language model is downloaded when the user turns the translation on.
class Translator : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool available READ available CONSTANT) // this build has the engine
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed) // "idle", "downloading", "starting", "ready", "failed"
    Q_PROPERTY(int progress READ progress NOTIFY changed) // of the download, percent
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // The subtitles on now are being translated: hide the original and show "text" instead.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY changed) // the picture stands still
    Q_PROPERTY(QString text READ text NOTIFY textChanged)

public:
    explicit Translator(QObject *parent = nullptr);
    ~Translator() override;

    // How much earlier the subtitles should be taken from the buffer. A sentence can be translated only when it is
    // complete, so without this the translation would always be late by its length.
    static constexpr int LeadMs = 7000;
    Q_PROPERTY(int leadMs MEMBER m_leadMs CONSTANT)

    bool available() const { return !m_engine.isEmpty(); }
    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString state() const { return m_state; }
    int progress() const { return m_progress; }
    QString error() const { return m_error; }
    bool active() const { return m_enabled && m_showing && !m_foreign && m_state == QLatin1String("ready"); }
    bool paused() const { return m_pausedAt >= 0; }
    void setPaused(bool paused);
    QString text() const { return m_text; }

    // Another channel or subtitle track. An empty language means "unknown", showing = false: no text subtitles.
    Q_INVOKABLE void reset(bool showing, const QString &language);
    // The original text has changed; it will be spoken in aheadMs.
    Q_INVOKABLE void feed(const QString &original, int aheadMs);
    Q_INVOKABLE void retry();

signals:
    void changed();
    void activeChanged();
    void textChanged();

private:
    struct Line {
        QString text;
        qint64 due = 0;
        bool speaker = false;
    };
    struct Part {
        QString name, location, sha256;
        qint64 size = 0;
    };

    void notify();
    void setState(const QString &state, const QString &error = {});
    void prepare(); // whatever is missing: the model, the process
    void download(QList<Part> parts, bool pinned);
    void findNewerModel();
    void start();
    void stop();
    void readAnswers();
    void send(const QList<SentenceBuilder::Sentence> &sentences);
    void tick();
    qint64 now() const { return (m_pausedAt >= 0 ? m_pausedAt : m_clock.elapsed()) - m_pausedTotal; }
    void show(const QString &text);
    bool modelReady() const;

    int m_leadMs = LeadMs;
    QString m_engine, m_modelDir;
    bool m_enabled = false;
    bool m_showing = false;
    bool m_foreign = false; // not English
    bool m_wasActive = false;
    bool m_languageKnown = false;
    QString m_state = QStringLiteral("idle");
    QString m_error;
    int m_progress = 0;

    QNetworkAccessManager m_net;
    QPointer<QNetworkReply> m_reply;
    QPointer<QProcess> m_process;
    int m_crashes = 0;
    QTimer m_stopTimer;

    SentenceBuilder m_builder;
    QElapsedTimer m_clock;
    qint64 m_pausedAt = -1, m_pausedTotal = 0;
    QTimer m_tick;
    int m_aheadMs = 0;
    QQueue<Line> m_asked;  // in the engine; no text here
    qsizetype m_stale = 0; // so many of the first answers belong to the previous channel
    QQueue<Line> m_lines;  // translated, waiting for their time
    QString m_text;
    qint64 m_keepUntil = 0;
    qint64 m_hideAt = 0;
};
