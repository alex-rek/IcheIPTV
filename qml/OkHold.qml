// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Tells a short press of OK from a long one: a remote has no other spare button.
Timer {
    id: root
    property bool down: false
    signal tapped()
    signal held()

    interval: 600
    onTriggered: { down = false; held() }

    function press(event) {
        if (event.isAutoRepeat || down)
            return
        down = true
        restart()
    }
    // A release without a press here belongs to whatever had the focus before.
    function release(event) {
        if (event.isAutoRepeat || !down)
            return
        down = false
        stop()
        tapped()
    }
    function cancel() { down = false; stop() }
}
