// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: root
    property bool latin: false        // which layout the on-screen keyboard starts with
    property bool submitOnDone: false // its "Done" also acts as Enter
    property bool typing: false       // a real keyboard is in use

    implicitHeight: 42
    leftPadding: 12
    rightPadding: 12
    color: Theme.text
    placeholderTextColor: Theme.dim
    selectionColor: Theme.accent
    selectByMouse: true
    font.pixelSize: Theme.normal
    onTextEdited: typing = true
    onActiveFocusChanged: if (activeFocus) typing = false
    // Enter submits what was typed on a real keyboard. Without any typing it comes from a remote,
    // which needs the on-screen keyboard.
    Keys.onPressed: event => {
        if (Theme.isOk(event) && !typing) {
            event.accepted = true
            if (!event.isAutoRepeat)
                root.Window.window.openKeyboard(root)
        }
    }
    background: Rectangle {
        radius: 8
        color: Theme.raised
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Theme.focus : Theme.line
    }
}
