// IcheIPTV - IPTV player for Windows and Linux
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Library.h"
#include "Proxy.h"

#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QNetworkDiskCache>
#include <QQmlApplicationEngine>
#include <QQmlNetworkAccessManagerFactory>
#include <QQuickWindow>
#include <QSettings>

#include <clocale>
#include <cstdio>
#include <cstdlib>

#ifdef ICHEIPTV_UI_SCRIPT
void runUiScript(QQuickWindow *window);
#endif

namespace {

// Channel logos: thousands of small pictures that hardly ever change.
class LogoNetworkFactory : public QQmlNetworkAccessManagerFactory
{
public:
    explicit LogoNetworkFactory(const QString &dir) : m_dir(dir) {}

    QNetworkAccessManager *create(QObject *parent) override
    {
        auto *manager = new QNetworkAccessManager(parent);
        auto *cache = new QNetworkDiskCache(manager);
        cache->setCacheDirectory(m_dir);
        cache->setMaximumCacheSize(100 * 1024 * 1024);
        manager->setCache(cache);
        manager->setTransferTimeout(15000);
        return manager;
    }

private:
    QString m_dir;
};

// TV systems (IcheOS) turn on Qt's system-wide on-screen keyboard for every program. IcheIPTV has its own, made for
// a remote; together they flicker and take the focus from each other. Other input methods are left alone.
void disableSystemKeyboard()
{
    for (const char *name : {"QT_IM_MODULE", "QT_IM_MODULES"}) { // the second one is a list, since Qt 6.7
        QByteArrayList modules = qgetenv(name).split(';');
        if (modules.removeAll("qtvirtualkeyboard") > 0)
            qputenv(name, modules.isEmpty() ? QByteArray("compose") : modules.join(';'));
    }
}

} // namespace

int main(int argc, char *argv[])
{
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL); // MpvObject draws through OpenGL
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");

    disableSystemKeyboard();

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("IcheIPTV"));
    QGuiApplication::setApplicationVersion(QStringLiteral(ICHEIPTV_VERSION));
    QGuiApplication::setOrganizationName(QStringLiteral("Artic Fox Apps"));
    QGuiApplication::setDesktopFileName(QStringLiteral("icheiptv"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/IcheIPTV/icheiptv.png")));

    // Portable mode: with "portable.txt" next to the program everything is kept in a "data" folder beside it.
    const QDir appDir(QCoreApplication::applicationDirPath());
    if (appDir.exists(QStringLiteral("portable.txt")))
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, appDir.filePath(QStringLiteral("data")));

    std::setlocale(LC_NUMERIC, "C"); // required by libmpv; Qt changes it on startup

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption fullscreen(QStringLiteral("fullscreen"), QStringLiteral("Start in fullscreen (TV mode)."));
    parser.addOption(fullscreen);
    parser.process(app);

    Proxy::instance(); // before the first request
    LogoNetworkFactory logos(Library::cacheDir() + QStringLiteral("/logos"));
    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&logos);
    engine.setInitialProperties({{QStringLiteral("startFullscreen"), parser.isSet(fullscreen)}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     []() { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("IcheIPTV", "Main");
#ifdef ICHEIPTV_UI_SCRIPT
    if (!engine.rootObjects().isEmpty())
        runUiScript(qobject_cast<QQuickWindow *>(engine.rootObjects().first()));
#endif

    const int code = app.exec();
    // Tearing down libmpv's render context can hang on Windows once the window is gone (seen in SingeeIcheTV),
    // and everything worth saving has been saved by now.
    std::fflush(nullptr);
    std::_Exit(code);
}
