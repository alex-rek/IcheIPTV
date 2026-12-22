// SPDX-License-Identifier: GPL-3.0-or-later
#include "Proxy.h"
#include "Settings.h"

#include <QFile>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QUrl>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dpapi.h>
#endif

namespace {

// For everything that goes through Qt. Called from several threads.
class Factory : public QNetworkProxyFactory
{
public:
    Factory(const ProxyBridge *bridge, const std::atomic<bool> &enabled) : m_bridge(bridge), m_enabled(enabled) {}
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery &query) override
    {
        return {!m_enabled || bypassesProxy(query.peerHostName()) ? QNetworkProxy(QNetworkProxy::NoProxy) : m_bridge->upstream()};
    }

private:
    const ProxyBridge *m_bridge;
    const std::atomic<bool> &m_enabled;
};

// On Windows the password is encrypted for the current user; on Linux the settings file is readable by its owner only.
QByteArray protect(const QByteArray &data, bool encrypt)
{
#ifdef Q_OS_WIN
    if (data.isEmpty())
        return {};
    DATA_BLOB in{DWORD(data.size()), reinterpret_cast<BYTE *>(const_cast<char *>(data.constData()))};
    DATA_BLOB out{};
    const BOOL ok = encrypt ? CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
                            : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok)
        return {}; // for example, a portable copy moved to another computer
    const QByteArray result(reinterpret_cast<char *>(out.pbData), qsizetype(out.cbData));
    LocalFree(out.pbData);
    return result;
#else
    Q_UNUSED(encrypt)
    return data;
#endif
}

} // namespace

Proxy *Proxy::instance()
{
    static auto *proxy = new Proxy; // lives as long as the program
    return proxy;
}

Proxy::Proxy() : m_bridge(new ProxyBridge)
{
    const QSettings s = openSettings();
    m_mode = s.value(QStringLiteral("proxy/mode"), QStringLiteral("off")).toString();
    m_type = s.value(QStringLiteral("proxy/type"), QStringLiteral("http")).toString();
    m_host = s.value(QStringLiteral("proxy/host")).toString();
    m_port = s.value(QStringLiteral("proxy/port")).toInt();
    m_user = s.value(QStringLiteral("proxy/user")).toString();
    m_password = QString::fromUtf8(protect(QByteArray::fromBase64(s.value(QStringLiteral("proxy/password")).toByteArray()), false));

    m_net.setTransferTimeout(15000);
    m_bridge->moveToThread(&m_thread);
    m_thread.start();
    QMetaObject::invokeMethod(m_bridge, [this]() { m_bridge->listen(); }, Qt::BlockingQueuedConnection);
    apply();
    QNetworkProxyFactory::setApplicationProxyFactory(new Factory(m_bridge, m_everything));
}

void Proxy::apply()
{
    QNetworkProxy proxy(QNetworkProxy::NoProxy);
    if (m_mode != QLatin1String("off"))
        proxy = QNetworkProxy(m_type == QLatin1String("socks5") ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy, m_host,
                              quint16(m_port), m_user, m_password);
    m_bridge->setUpstream(proxy);
    m_everything = m_mode == QLatin1String("all");
}

QString Proxy::playerAddress() const
{
    if (m_mode == QLatin1String("off"))
        return {};
    const QString address = m_bridge->address();
    // Without the bridge channels must fail rather than quietly go around the proxy.
    return address.isEmpty() ? QStringLiteral("http://127.0.0.1:9") : address;
}

QString Proxy::save(const QString &mode, const QString &type, const QString &host, const QString &port, const QString &user,
                    const QString &password)
{
    QString name = host.trimmed();
    int number = port.trimmed().toInt();
    if (name.contains(QLatin1String("://"))) // pasted together with the scheme
        name = name.section(QStringLiteral("://"), 1);
    while (name.endsWith(u'/'))
        name.chop(1);
    if (name.count(u':') == 1) {
        if (!number)
            number = name.section(u':', 1).toInt();
        name = name.section(u':', 0, 0);
    }
    if (mode != QLatin1String("off")) {
        if (name.isEmpty() || name.contains(u' ') || name.contains(u'/') || name.contains(u'@'))
            return tr("Укажите адрес прокси-сервера, например proxy.example.com");
        if (number < 1 || number > 65535)
            return tr("Укажите порт от 1 до 65535");
    }
    m_mode = mode;
    m_type = type;
    m_host = name;
    m_port = number;
    m_user = user.trimmed();
    m_password = password;

    QSettings s = openSettings();
    s.setValue(QStringLiteral("proxy/mode"), m_mode);
    s.setValue(QStringLiteral("proxy/type"), m_type);
    s.setValue(QStringLiteral("proxy/host"), m_host);
    s.setValue(QStringLiteral("proxy/port"), m_port);
    s.setValue(QStringLiteral("proxy/user"), m_user);
    s.setValue(QStringLiteral("proxy/password"), QString::fromLatin1(protect(m_password.toUtf8(), true).toBase64()));
    s.sync();
    QFile::setPermissions(s.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    apply();
    ++m_testNumber;
    setTest(false, false, {});
    emit changed();
    return {};
}

void Proxy::setTest(bool testing, bool passed, const QString &result)
{
    m_testing = testing;
    m_testPassed = passed;
    m_testResult = result;
    emit testChanged();
}

void Proxy::test()
{
    const int number = ++m_testNumber;
    setTest(true, false, tr("Проверяю соединение…"));
    m_net.setProxy(server()); // whatever the mode is
    m_net.clearConnectionCache(); // a connection made with the previous settings proves nothing
    QNetworkRequest request(QUrl(QStringLiteral("https://iptv-org.github.io/iptv/")));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("IcheIPTV/" ICHEIPTV_VERSION));
    QNetworkReply *reply = m_net.head(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, number]() {
        reply->deleteLater();
        if (number != m_testNumber)
            return;
        // Any answer of the site means that the proxy let the request through.
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() > 0 && reply->error() != QNetworkReply::ProxyAuthenticationRequiredError) {
            setTest(false, true, m_mode == QLatin1String("off") ? tr("Соединение без прокси работает") : tr("Прокси работает"));
            return;
        }
        switch (reply->error()) {
        case QNetworkReply::ProxyAuthenticationRequiredError:
            setTest(false, false, tr("Прокси не принял логин или пароль"));
            break;
        case QNetworkReply::ProxyNotFoundError:
            setTest(false, false, tr("Прокси-сервер не найден"));
            break;
        case QNetworkReply::ProxyConnectionRefusedError:
        case QNetworkReply::ProxyConnectionClosedError:
            setTest(false, false, tr("Прокси-сервер не принимает соединение"));
            break;
        case QNetworkReply::ProxyTimeoutError:
        case QNetworkReply::OperationCanceledError:
        case QNetworkReply::TimeoutError:
            setTest(false, false, tr("Прокси-сервер не отвечает"));
            break;
        default:
            setTest(false, false, tr("Нет соединения. Проверьте адрес, порт и тип прокси"));
        }
    });
}
