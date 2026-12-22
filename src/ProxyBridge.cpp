// SPDX-License-Identifier: GPL-3.0-or-later
#include "ProxyBridge.h"

#include <QHostAddress>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QUrl>

#include <utility>

namespace {

constexpr qint64 chunk = 256 * 1024;
constexpr qsizetype maxHead = 64 * 1024;

// One connection of the player.
class Session : public QObject
{
public:
    Session(QTcpSocket *client, const ProxyBridge *bridge) : QObject(client), m_client(client), m_bridge(bridge)
    {
        m_client->setReadBufferSize(chunk);
        connect(m_client, &QTcpSocket::readyRead, this, &Session::readClient);
        connect(m_client, &QTcpSocket::bytesWritten, this, &Session::toClient);
        connect(m_client, &QTcpSocket::disconnected, m_client, &QObject::deleteLater);
        readClient();
    }

private:
    void readClient()
    {
        if (m_tunnel) {
            toServer();
            return;
        }
        m_head += m_client->readAll();
        const qsizetype end = m_head.indexOf("\r\n\r\n");
        if (end < 0) {
            if (m_head.size() > maxHead)
                refuse("400 Bad Request");
            return;
        }
        const QByteArray head = m_head.left(end);
        m_pending = m_head.mid(end + 4);
        m_head.clear();
        request(head);
    }

    void request(const QByteArray &head)
    {
        QList<QByteArray> lines = head.split('\n');
        const QList<QByteArray> first = lines.takeFirst().trimmed().split(' ');
        bool allowed = false;
        QByteArray headers;
        for (const QByteArray &raw : std::as_const(lines)) {
            const QByteArray line = raw.trimmed();
            const QByteArray name = line.left(line.indexOf(':')).trimmed().toLower();
            if (name == "proxy-authorization")
                allowed = line.mid(line.indexOf(':') + 1).trimmed() == m_bridge->authorization();
            else if (name != "connection" && name != "proxy-connection" && !line.isEmpty())
                headers += line + "\r\n";
        }
        if (!allowed) {
            refuse("407 Proxy Authentication Required", "Proxy-Authenticate: Basic realm=\"IcheIPTV\"\r\n");
            return;
        }
        if (first.size() != 3) {
            refuse("400 Bad Request");
            return;
        }

        QNetworkProxy proxy = m_bridge->upstream();
        if (first[0] == "CONNECT") {
            const QUrl target(QStringLiteral("//") + QString::fromLatin1(first[1]));
            if (target.host().isEmpty() || target.port() <= 0) {
                refuse("400 Bad Request");
                return;
            }
            m_tunnel = true;
            open(target.host(), quint16(target.port()), proxy, {});
            return;
        }
        const QUrl url(QString::fromLatin1(first[1]));
        if (url.scheme() != QLatin1String("http") || url.host().isEmpty()) {
            refuse("400 Bad Request");
            return;
        }
        // One request per connection: the next one may be for another server.
        headers += "Connection: close\r\n";
        if (proxy.type() == QNetworkProxy::HttpProxy && !bypassesProxy(url.host())) {
            // Many HTTP proxies allow tunnels to port 443 only, so plain requests are handed to the proxy itself.
            if (!proxy.user().isEmpty())
                headers += "Proxy-Authorization: Basic " + (proxy.user() + u':' + proxy.password()).toUtf8().toBase64() + "\r\n";
            const QString host = proxy.hostName();
            const quint16 port = proxy.port();
            open(host, port, QNetworkProxy(QNetworkProxy::NoProxy), first[0] + ' ' + first[1] + " HTTP/1.1\r\n" + headers + "\r\n");
            return;
        }
        QByteArray path = url.path(QUrl::FullyEncoded).toLatin1();
        if (path.isEmpty())
            path = "/";
        if (url.hasQuery())
            path += '?' + url.query(QUrl::FullyEncoded).toLatin1();
        open(url.host(), quint16(url.port(80)), proxy, first[0] + ' ' + path + " HTTP/1.1\r\n" + headers + "\r\n");
    }

    void open(const QString &host, quint16 port, const QNetworkProxy &proxy, const QByteArray &firstBytes)
    {
        if (m_server) { // the previous request on this connection is over
            m_server->disconnect(this);
            m_server->abort();
            m_server->deleteLater();
        }
        auto *server = m_server = new QTcpSocket(this);
        m_answered = false;
        server->setReadBufferSize(chunk);
        server->setProxy(bypassesProxy(host) ? QNetworkProxy(QNetworkProxy::NoProxy) : proxy);
        connect(server, &QTcpSocket::connected, this, [this, firstBytes]() {
            if (m_tunnel) {
                m_client->write("HTTP/1.1 200 Connection established\r\n\r\n");
                m_answered = true;
            }
            m_server->write(firstBytes + std::exchange(m_pending, {}));
            toServer();
        });
        connect(server, &QTcpSocket::readyRead, this, &Session::toClient);
        connect(server, &QTcpSocket::bytesWritten, this, [this]() {
            if (m_tunnel)
                toServer();
        });
        connect(server, &QTcpSocket::disconnected, this, &Session::toClient);
        connect(server, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
            if (error == QAbstractSocket::RemoteHostClosedError)
                return; // the end of the data; "disconnected" follows
            if (m_answered)
                m_client->disconnectFromHost();
            else
                refuse("502 Bad Gateway");
        });
        server->connectToHost(host, port);
    }

    // Both directions stop reading while the other side is slow: the player pauses when its buffer is full.
    void toClient()
    {
        if (!m_server)
            return;
        while (m_server->bytesAvailable() > 0 && m_client->bytesToWrite() < 2 * chunk) {
            m_client->write(m_server->read(chunk));
            m_answered = true;
        }
        if (m_server->state() == QAbstractSocket::UnconnectedState && m_answered && !m_server->bytesAvailable())
            m_client->disconnectFromHost(); // after everything has been sent
    }
    void toServer()
    {
        if (!m_server || m_server->state() != QAbstractSocket::ConnectedState)
            return;
        while (m_client->bytesAvailable() > 0 && m_server->bytesToWrite() < 2 * chunk)
            m_server->write(m_client->read(chunk));
    }

    void refuse(const QByteArray &status, const QByteArray &headers = {})
    {
        m_answered = true;
        m_client->write("HTTP/1.1 " + status + "\r\n" + headers + "Content-Length: 0\r\nConnection: close\r\n\r\n");
        m_client->disconnectFromHost();
    }

    QTcpSocket *m_client;
    QTcpSocket *m_server = nullptr;
    const ProxyBridge *m_bridge;
    QByteArray m_head;
    QByteArray m_pending; // came together with the request
    bool m_tunnel = false;
    bool m_answered = false;
};

} // namespace

bool bypassesProxy(const QString &host)
{
    if (host == QLatin1String("localhost") || host.endsWith(QLatin1String(".local"), Qt::CaseInsensitive))
        return true;
    const QHostAddress address(host);
    return !address.isNull() && (address.isLoopback() || address.isLinkLocal() || address.isPrivateUse());
}

ProxyBridge::ProxyBridge()
{
    quint32 random[4];
    QRandomGenerator::system()->fillRange(random);
    m_password = QByteArray(reinterpret_cast<const char *>(random), sizeof random).toHex();
    m_authorization = "Basic " + ("iche:" + m_password).toBase64();
}

bool ProxyBridge::listen()
{
    m_server = new QTcpServer(this);
    m_server->setProxy(QNetworkProxy::NoProxy); // the server itself, not what it forwards
    connect(m_server, &QTcpServer::newConnection, this, [this]() {
        while (QTcpSocket *client = m_server->nextPendingConnection())
            new Session(client, this);
    });
    if (!m_server->listen(QHostAddress::LocalHost))
        return false;
    m_port = m_server->serverPort();
    return true;
}

QString ProxyBridge::address() const
{
    return m_port ? QStringLiteral("http://iche:%1@127.0.0.1:%2").arg(QString::fromLatin1(m_password)).arg(m_port) : QString();
}

void ProxyBridge::setUpstream(const QNetworkProxy &proxy)
{
    const QMutexLocker lock(&m_mutex);
    m_upstream = proxy;
}

QNetworkProxy ProxyBridge::upstream() const
{
    const QMutexLocker lock(&m_mutex);
    return m_upstream;
}
