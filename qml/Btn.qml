// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Rectangle {
    id: root
    property alias text: label.text
    property bool checked: false
    property bool danger: false
    signal clicked()

    implicitWidth: label.implicitWidth + 32
    implicitHeight: 42
    radius: 8
    opacity: enabled ? 1 : 0.45
    color: checked ? Theme.accent : mouse.containsMouse || activeFocus ? Theme.line : Theme.raised
    border.width: activeFocus ? 2 : 0
    border.color: Theme.focus
    activeFocusOnTab: enabled

    Accessible.role: Accessible.Button
    Accessible.name: text

    Text {
        id: label
        anchors.centerIn: parent
        color: root.danger ? Theme.danger : Theme.text
        font.pixelSize: Theme.normal
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: { root.forceActiveFocus(); root.clicked() }
    }
    Keys.onPressed: event => {
        if (Theme.isOk(event) || event.key === Qt.Key_Space) {
            event.accepted = true
            if (!event.isAutoRepeat)
                root.clicked()
        }
    }
}
