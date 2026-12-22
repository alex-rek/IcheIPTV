// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QMutex>
#include <QNetworkProxy>
#include <QObject>
#include <QTcpServer>

// Addresses in the home network (a tuner, a local server) never go through the proxy.
bool bypassesProxy(const QString &host);

// The player only knows HTTP proxies. It talks to this one on the loopback interface, which passes everything on
// through the user's proxy, HTTP or SOCKS5, and adds the login. A random password keeps other programs out.
class ProxyBridge : public QObject
{
    Q_OBJECT

public:
    ProxyBridge();

    // Call once, in the thread that is going to serve the connections.
    bool listen();
    QString address() const; // http://user:password@127.0.0.1:port, empty when not listening

    // Thread-safe; for new connections.
    void setUpstream(const QNetworkProxy &proxy);
    QNetworkProxy upstream() const;
    const QByteArray &authorization() const { return m_authorization; }

private:
    QTcpServer *m_server = nullptr;
    QByteArray m_password;
    QByteArray m_authorization; // the expected header value
    quint16 m_port = 0;
    mutable QMutex m_mutex;
    QNetworkProxy m_upstream{QNetworkProxy::NoProxy};
};
