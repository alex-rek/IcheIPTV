// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled in only with -DICHEIPTV_UI_SCRIPT=ON; see CMakeLists.txt.
#include <QCoreApplication>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QTimer>

#include <memory>

namespace {

void press(QQuickWindow *window, int key, const QString &text)
{
    // The window is never active for the system, so tell Qt Quick otherwise.
    QFocusEvent focus(QEvent::FocusIn);
    QCoreApplication::sendEvent(window, &focus);
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(window, &down);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(window, &up);
}

void step(QQuickWindow *window, std::shared_ptr<QStringList> steps)
{
    if (steps->isEmpty())
        return;
    const QString line = steps->takeFirst().trimmed();
    const QString verb = line.section(u' ', 0, 0);
    const QString arg = line.section(u' ', 1);
    int delay = 80;
    if (verb == QLatin1String("wait")) {
        delay = arg.toInt();
    } else if (verb == QLatin1String("key")) {
        const QKeyCombination combination = QKeySequence(arg)[0];
        press(window, combination.key(), arg.size() == 1 ? arg.toLower() : QString());
    } else if (verb == QLatin1String("hold")) {
        const int key = QKeySequence(arg)[0].key();
        QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &down);
        QTimer::singleShot(900, window, [window, key]() {
            QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &up);
        });
        delay = 1000;
    } else if (verb == QLatin1String("text")) {
        for (const QChar c : arg)
            press(window, c.toUpper().unicode(), c);
    } else if (verb == QLatin1String("click")) {
        const QPointF at(arg.section(u' ', 0, 0).toDouble(), arg.section(u' ', 1, 1).toDouble());
        QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &down);
        QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &up);
    } else if (verb == QLatin1String("shot")) {
        qInfo("shot %s: %s", qPrintable(arg), window->grabWindow().save(arg) ? "ok" : "FAILED");
    } else if (verb == QLatin1String("quit")) {
        QCoreApplication::quit();
    }
    QTimer::singleShot(delay, window, [=]() { step(window, steps); });
}

} // namespace

void runUiScript(QQuickWindow *window)
{
    const QString script = qEnvironmentVariable("ICHEIPTV_SCRIPT");
    if (script.isEmpty())
        return;
#ifdef Q_OS_WIN
    window->setFlag(Qt::WindowDoesNotAcceptFocus);
    // Out of the user's sight. Side by side, because a window covered by another one is not drawn and plays nothing.
    window->setPosition(-4000 - 1300 * int(QCoreApplication::applicationPid() / 4 % 8), 100);
#endif
    step(window, std::make_shared<QStringList>(script.split(u';', Qt::SkipEmptyParts)));
}
