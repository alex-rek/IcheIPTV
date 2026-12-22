// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ProxyBridge.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QQmlEngine>
#include <QThread>

#include <atomic>
#include <QtQml/qqmlregistration.h>

// The user's proxy server: for playlists, guides and logos through Qt, for channels through ProxyBridge.
class Proxy : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString mode READ mode NOTIFY changed) // "off", "all", "selected" = only the channels the user has marked
    Q_PROPERTY(QString type READ type NOTIFY changed) // "http", "socks5"
    Q_PROPERTY(QString host READ host NOTIFY changed)
    Q_PROPERTY(int port READ port NOTIFY changed)
    Q_PROPERTY(QString user READ user NOTIFY changed)
    Q_PROPERTY(QString password READ password NOTIFY changed)
    Q_PROPERTY(bool testing READ testing NOTIFY testChanged)
    Q_PROPERTY(bool testPassed READ testPassed NOTIFY testChanged)
    Q_PROPERTY(QString testResult READ testResult NOTIFY testChanged)

public:
    static Proxy *instance(); // create it before anything uses the network
    static Proxy *create(QQmlEngine *, QJSEngine *)
    {
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
        return instance();
    }

    QString mode() const { return m_mode; }
    QString type() const { return m_type; }
    QString host() const { return m_host; }
    int port() const { return m_port; }
    QString user() const { return m_user; }
    QString password() const { return m_password; }
    QString playerAddress() const; // for mpv, empty when off
    QNetworkProxy server() const { return m_bridge->upstream(); }
    bool testing() const { return m_testing; }
    bool testPassed() const { return m_testPassed; }
    QString testResult() const { return m_testResult; }

    // Returns an error text, empty on success.
    Q_INVOKABLE QString save(const QString &mode, const QString &type, const QString &host, const QString &port,
                             const QString &user, const QString &password);
    Q_INVOKABLE void test();

signals:
    void changed();
    void testChanged();

private:
    Proxy();
    void apply();
    void setTest(bool testing, bool passed, const QString &result);

    std::atomic<bool> m_everything{false}; // read by the network threads
    QString m_mode, m_type, m_host, m_user, m_password;
    int m_port = 0;
    ProxyBridge *m_bridge;
    QThread m_thread;
    QNetworkAccessManager m_net;
    int m_testNumber = 0;
    bool m_testing = false;
    bool m_testPassed = false;
    QString m_testResult;
};
