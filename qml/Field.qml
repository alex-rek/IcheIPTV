// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: root
    implicitHeight: 42
    leftPadding: 12
    rightPadding: 12
    color: Theme.text
    placeholderTextColor: Theme.dim
    selectionColor: Theme.accent
    selectByMouse: true
    font.pixelSize: Theme.normal
    background: Rectangle {
        radius: 8
        color: Theme.raised
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Theme.focus : Theme.line
    }
}
