// SPDX-License-Identifier: GPL-3.0-or-later
#include "Translator.h"
#include "Settings.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace {

Q_LOGGING_CATEGORY(lcTranslator, "icheiptv.translator", QtInfoMsg) // QT_LOGGING_RULES="icheiptv.translator.debug=true"

// Mozilla's English-Russian model, the one Firefox uses (MPL-2.0).
const QString Attachments = QStringLiteral("https://firefox-settings-attachments.cdn.mozilla.net/");
const QString Records = QStringLiteral("https://firefox.settings.services.mozilla.com/v1/buckets/main/collections/"
                                       "translations-models/records?fromLang=en&toLang=ru");
const QStringList PartNames{QStringLiteral("model.bin"), QStringLiteral("lex.bin"), QStringLiteral("vocab.spm")};

QString findEngine()
{
    const QDir app(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const QStringList places{QStringLiteral("icheiptv-translate.exe")};
#else
    const QStringList places{QStringLiteral("../lib/icheiptv/icheiptv-translate"), QStringLiteral("icheiptv-translate")};
#endif
    for (const QString &place : places) {
        if (QFileInfo(app.filePath(place)).isExecutable())
            return QDir::cleanPath(app.filePath(place));
    }
    return {};
}

} // namespace

Translator::Translator(QObject *parent) : QObject(parent), m_engine(findEngine())
{
    const QDir app(QCoreApplication::applicationDirPath());
    m_modelDir = (app.exists(QStringLiteral("portable.txt")) ? app.filePath(QStringLiteral("data"))
                      : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)) + QStringLiteral("/translator-en-ru");
    m_enabled = available() && openSettings().value(QStringLiteral("translateSubtitles")).toBool();
    m_net.setTransferTimeout(30000);
    m_clock.start();
    m_tick.setInterval(100);
    connect(&m_tick, &QTimer::timeout, this, &Translator::tick);
    m_stopTimer.setSingleShot(true);
    m_stopTimer.setInterval(60000);
    connect(&m_stopTimer, &QTimer::timeout, this, &Translator::stop);
    if (m_enabled && !modelReady())
        prepare();
}

Translator::~Translator()
{
    stop();
}

bool Translator::modelReady() const
{
    return std::all_of(PartNames.cbegin(), PartNames.cend(), [this](const QString &name) { return QFileInfo(m_modelDir + u'/' + name).size() > 0; });
}

void Translator::notify()
{
    if (active() != m_wasActive) {
        m_wasActive = active();
        if (m_wasActive)
            m_tick.start();
        emit activeChanged();
    }
    emit changed();
}

void Translator::setState(const QString &state, const QString &error)
{
    qCDebug(lcTranslator, "%lld state %s %s", now(), qPrintable(state), qPrintable(error));
    m_state = state;
    m_error = error;
    notify();
}

void Translator::setEnabled(bool on)
{
    if (on == m_enabled || !available())
        return;
    m_enabled = on;
    openSettings().setValue(QStringLiteral("translateSubtitles"), on);
    if (on) {
        m_crashes = 0;
        if (m_state == QLatin1String("failed"))
            m_state = QStringLiteral("idle");
        notify();
        prepare();
    } else {
        if (m_reply)
            m_reply->abort();
        reset(m_showing, {});
        stop();
    }
}

void Translator::retry()
{
    m_crashes = 0;
    if (m_enabled && m_state == QLatin1String("failed")) {
        setState(QStringLiteral("idle"));
        prepare();
    }
}

void Translator::prepare()
{
    if (!m_enabled || m_reply || m_process || m_state == QLatin1String("failed"))
        return;
    if (modelReady()) {
        if (m_showing) // the engine takes memory, so it runs only while there is something to translate
            start();
        return;
    }
    // Version 2.1.
    const QString dir = QStringLiteral("main-workspace/translations-models/");
    download({{PartNames[0], dir + QStringLiteral("db6b48bb-b563-4ea1-bbf4-b033fa9cc482.bin"),
               QStringLiteral("184cb5cda528eeefc0f75f5d0035d787b71d74af135e3c5608d01ae02ecfb920"), 31561787},
              {PartNames[1], dir + QStringLiteral("e88cc45c-0e0b-45d3-a957-8d1ba3a9b5aa.bin"),
               QStringLiteral("4d91839726b960e70b6d05c53d0cffd16262832b1c0e1ea99d66f412dcc6a239"), 2774540},
              {PartNames[2], dir + QStringLiteral("568807dd-9620-4c4d-a0b5-d651d64c0ab0.spm"),
               QStringLiteral("56ee63e14e8cb926c394242adc3ed7cc602644c3d33058cff2ce2959d52a6258"), 904455}}, true);
}

// All parts are kept in memory until the last one has arrived, so the parts on the disk always fit each other.
void Translator::download(QList<Part> parts, bool pinned)
{
    struct Job {
        QList<Part> parts;
        QByteArrayList data;
        qint64 done = 0, total = 0;
    };
    auto job = std::make_shared<Job>();
    job->parts = std::move(parts);
    for (const Part &part : std::as_const(job->parts))
        job->total += part.size;
    m_progress = 0;
    setState(QStringLiteral("downloading"));

    auto next = std::make_shared<std::function<void()>>();
    *next = [this, job, pinned, weak = std::weak_ptr(next)]() {
        const auto self = weak.lock();
        const Part part = job->parts[job->data.size()];
        QNetworkReply *reply = m_net.get(QNetworkRequest(QUrl(Attachments + part.location)));
        m_reply = reply;
        connect(reply, &QNetworkReply::downloadProgress, this, [this, job](qint64 received, qint64) {
            const int percent = int(std::min<qint64>(99, (job->done + received) * 100 / std::max<qint64>(1, job->total)));
            if (percent != m_progress) {
                m_progress = percent;
                notify();
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, job, reply, part, pinned, self]() {
            reply->deleteLater();
            m_reply = nullptr;
            if (!m_enabled) {
                setState(QStringLiteral("idle"));
                return;
            }
            const QByteArray data = reply->readAll();
            const bool intact = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == part.sha256.toLatin1();
            if (reply->error() != QNetworkReply::NoError || !intact) {
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (pinned && (status == 403 || status == 404 || status == 410))
                    findNewerModel();
                else
                    setState(QStringLiteral("failed"), tr("Не удалось скачать языковую модель. Проверьте интернет и попробуйте ещё раз."));
                return;
            }
            job->data.append(data);
            job->done += data.size();
            if (job->data.size() < job->parts.size()) {
                (*self)();
                return;
            }
            QDir().mkpath(m_modelDir);
            for (qsizetype i = 0; i < job->parts.size(); ++i) {
                QSaveFile file(m_modelDir + u'/' + job->parts[i].name);
                if (!file.open(QIODevice::WriteOnly) || file.write(job->data[i]) != job->data[i].size() || !file.commit()) {
                    setState(QStringLiteral("failed"), tr("Не удалось сохранить языковую модель: %1").arg(file.errorString()));
                    return;
                }
            }
            setState(QStringLiteral("idle"));
            prepare();
        });
    };
    (*next)();
}

// The model that this version was tested with is gone from the server.
void Translator::findNewerModel()
{
    QNetworkReply *reply = m_net.get(QNetworkRequest(QUrl(Records)));
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        m_reply = nullptr;
        if (!m_enabled) {
            setState(QStringLiteral("idle"));
            return;
        }
        static const QHash<QString, QString> types{{QStringLiteral("model"), PartNames[0]}, {QStringLiteral("lex"), PartNames[1]},
                                                   {QStringLiteral("vocab"), PartNames[2]}};
        QMap<QString, QMap<QString, Part>> versions;
        const QJsonArray records = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("data")).toArray();
        for (const QJsonValue &value : records) {
            const QJsonObject record = value.toObject();
            const QString version = record.value(QStringLiteral("version")).toString();
            const QString name = types.value(record.value(QStringLiteral("fileType")).toString());
            const QJsonObject file = record.value(QStringLiteral("attachment")).toObject();
            const qint64 size = file.value(QStringLiteral("size")).toInteger();
            // "2.1a1" is a trial version; another major version may need another engine.
            if (name.isEmpty() || !version.startsWith(QLatin1String("2.")) || version.contains(u'a') || size > 100 * 1024 * 1024)
                continue;
            versions[version].insert(name, {name, file.value(QStringLiteral("location")).toString(), file.value(QStringLiteral("hash")).toString(), size});
        }
        while (!versions.isEmpty()) {
            const QMap<QString, Part> newest = versions.take(versions.lastKey());
            if (newest.size() == PartNames.size()) {
                download(newest.values(), false);
                return;
            }
        }
        setState(QStringLiteral("failed"), tr("Не удалось скачать языковую модель. Попробуйте позже."));
    });
}

void Translator::start()
{
    auto *process = new QProcess(this);
    m_process = process;
    process->setWorkingDirectory(m_modelDir);
    process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(process, &QProcess::readyReadStandardOutput, this, &Translator::readAnswers);
    const auto lost = [this, process]() {
        if (m_process != process)
            return;
        m_process = nullptr;
        process->deleteLater();
        m_asked.clear();
        m_stale = 0;
        if (++m_crashes < 3) {
            setState(QStringLiteral("idle"));
            prepare();
        } else {
            setState(QStringLiteral("failed"), tr("Переводчик не запускается."));
        }
    };
    connect(process, &QProcess::finished, this, lost);
    connect(process, &QProcess::errorOccurred, this, [lost](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            lost();
    });
    setState(QStringLiteral("starting"));
    process->start(m_engine, QStringList());
}

void Translator::stop()
{
    m_stopTimer.stop();
    if (QProcess *process = std::exchange(m_process, nullptr)) {
        process->disconnect(this);
        process->closeWriteChannel(); // it leaves by itself
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        QTimer::singleShot(3000, process, &QProcess::kill);
    }
    m_asked.clear();
    m_stale = 0;
    if (m_state == QLatin1String("ready") || m_state == QLatin1String("starting"))
        m_state = QStringLiteral("idle");
    notify();
}

void Translator::reset(bool showing, const QString &language)
{
    m_showing = showing;
    // "und", "unknown": some channels write that
    m_languageKnown = language.startsWith(QLatin1String("en"), Qt::CaseInsensitive);
    m_foreign = !language.isEmpty() && !m_languageKnown && !language.startsWith(QLatin1String("un"), Qt::CaseInsensitive);
    m_builder.clear();
    m_lines.clear();
    m_stale = m_asked.size();
    m_keepUntil = m_hideAt = 0;
    show({});
    if (showing && m_enabled) {
        m_stopTimer.stop();
        prepare();
    } else if (m_process && !m_stopTimer.isActive()) {
        m_stopTimer.start();
    }
    notify();
}

void Translator::setPaused(bool paused)
{
    if (paused == this->paused())
        return;
    if (paused)
        m_pausedAt = m_clock.elapsed();
    else
        m_pausedTotal += m_clock.elapsed() - std::exchange(m_pausedAt, -1);
    emit changed();
}

void Translator::feed(const QString &original, int aheadMs)
{
    if (!active())
        return;
    m_aheadMs = aheadMs;
    send(m_builder.add(original, now(), aheadMs < 2000));
}

void Translator::send(const QList<SentenceBuilder::Sentence> &sentences)
{
    for (const SentenceBuilder::Sentence &sentence : sentences) {
        if (!sentence.english && !m_languageKnown) {
            m_foreign = true;
            m_lines.clear();
            m_stale = m_asked.size();
            show({});
            notify();
            return;
        }
        qCDebug(lcTranslator, "%lld heard, spoken at %lld..%lld: %s", now(), sentence.start + m_aheadMs,
                now() + m_aheadMs, qPrintable(sentence.text));
        m_asked.enqueue({{}, sentence.start + m_aheadMs, sentence.speaker});
        m_process->write(sentence.text.toUtf8() + '\n');
    }
}

void Translator::readAnswers()
{
    while (m_process && m_process->canReadLine()) {
        QString answer = QString::fromUtf8(m_process->readLine()).trimmed();
        if (m_state == QLatin1String("starting")) { // the first, empty line
            setState(QStringLiteral("ready"));
            continue;
        }
        if (m_asked.isEmpty())
            continue;
        m_crashes = 0;
        Line line = m_asked.dequeue();
        if (m_stale > 0) {
            --m_stale;
            continue;
        }
        while (answer.startsWith(u'-') || answer.startsWith(u'\u2013') || answer.startsWith(u'\u2014'))
            answer = answer.sliced(1).trimmed();
        if (!answer.isEmpty())
            answer[0] = answer[0].toUpper();
        line.text = answer;
        if (!line.text.isEmpty())
            m_lines.enqueue(line);
    }
}

void Translator::tick()
{
    if (!active()) {
        m_tick.stop();
        show({});
        return;
    }
    const qint64 now = this->now();
    send(m_builder.idle(now));
    while (!m_lines.isEmpty() && now - m_lines.head().due > 12000) // hopelessly late
        m_lines.dequeue();
    if (!m_lines.isEmpty() && m_lines.head().due <= now && now >= m_keepUntil) {
        const auto take = [this]() {
            const Line line = m_lines.dequeue();
            return line.speaker ? QStringLiteral("– ") + line.text : line.text;
        };
        const qint64 late = now - m_lines.head().due;
        QString text = take();
        // Short sentences go together, otherwise nobody could read them.
        while (!m_lines.isEmpty() && m_lines.head().due <= now + 1000 && text.size() + m_lines.head().text.size() < 110)
            text += (m_lines.head().speaker ? u'\n' : u' ') + take();
        const qint64 reading = text.size() * (m_lines.size() > 1 ? 25 : 45);
        m_keepUntil = now + std::clamp<qint64>(reading, 1000, 5000);
        m_hideAt = now + std::clamp<qint64>(text.size() * 80, 3000, 9000);
        qCDebug(lcTranslator, "%lld shown, late by %lld: %s", now, late, qPrintable(text));
        show(text);
    } else if (!m_text.isEmpty() && now >= m_hideAt) {
        show({});
    }
}

void Translator::show(const QString &text)
{
    if (text == m_text)
        return;
    m_text = text;
    emit textChanged();
}
