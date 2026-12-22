// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

FocusScope {
    id: root
    signal cancelled()
    visible: false
    enabled: visible

    function open() {
        visible = true
        stay.forceActiveFocus()
    }
    function cancel() {
        visible = false
        cancelled()
    }

    Keys.onPressed: event => {
        event.accepted = true
        if (event.key === Qt.Key_Left)
            stay.forceActiveFocus()
        else if (event.key === Qt.Key_Right)
            leave.forceActiveFocus()
        else if (Theme.isBack(event) || event.key === Qt.Key_Backspace)
            cancel()
    }

    Rectangle {
        anchors.fill: parent
        color: "#b0000000"
        MouseArea { anchors.fill: parent; onClicked: root.cancel() }
    }
    Rectangle {
        anchors.centerIn: parent
        width: 420
        height: 160
        radius: 12
        color: Theme.panel
        border.color: Theme.line
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 28
            text: qsTr("Выйти из IcheIPTV?")
            color: Theme.text
            font.pixelSize: Theme.large
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 88
            spacing: 12
            Btn { id: stay; width: 140; text: qsTr("Остаться"); onClicked: root.cancel() }
            Btn { id: leave; width: 140; text: qsTr("Выйти"); onClicked: root.Window.window.close() }
        }
    }
}
