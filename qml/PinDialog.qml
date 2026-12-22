// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import IcheIPTV

// Four digits, typed on a keyboard, with the number keys of a remote, or on the pad with the arrows and OK.
FocusScope {
    id: root
    required property Library library
    property bool creating: false
    property string pin: ""
    property string first: ""    // a new PIN is typed twice
    property string problem: ""
    property var done: null
    property var before: null    // had the focus
    property int key: 4
    visible: false
    enabled: visible

    readonly property var pad: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "⌫", "0", "✕"]

    // Asks for the PIN, or for a new one when there is none yet or create is set. onDone is called on success only.
    function open(create, onDone) {
        before = root.Window.activeFocusItem
        creating = create || !library.hasPin
        pin = ""
        first = ""
        problem = ""
        key = 4
        done = onDone
        visible = true
        forceActiveFocus()
    }
    function close(success) {
        visible = false
        pin = ""
        first = ""
        if (before)
            before.forceActiveFocus()
        const callback = done
        done = null
        if (success && callback)
            callback()
    }
    function press(symbol) {
        if (symbol === "✕") {
            close(false)
        } else if (symbol === "⌫") {
            pin = pin.slice(0, -1)
        } else if (pin.length < 4) {
            problem = ""
            pin += symbol
            if (pin.length === 4)
                complete.restart()
        }
    }
    Timer { // lets the fourth dot appear
        id: complete
        interval: 120
        onTriggered: {
            const typed = root.pin
            root.pin = ""
            if (!root.creating) {
                root.problem = root.library.unlockAdult(typed)
            } else if (!root.first) {
                root.first = typed
                return
            } else if (root.first !== typed) {
                root.first = ""
                root.problem = qsTr("PIN-коды не совпали, введите ещё раз")
            } else {
                root.problem = root.library.createPin(typed)
            }
            if (!root.problem)
                root.close(true)
        }
    }

    Keys.onPressed: event => {
        event.accepted = true
        if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9)
            press(String(event.key - Qt.Key_0))
        else if (event.key === Qt.Key_Left)
            key = key % 3 ? key - 1 : key + 2
        else if (event.key === Qt.Key_Right)
            key = key % 3 < 2 ? key + 1 : key - 2
        else if (event.key === Qt.Key_Up)
            key = (key + 9) % 12
        else if (event.key === Qt.Key_Down)
            key = (key + 3) % 12
        else if (event.key === Qt.Key_Backspace)
            press("⌫")
        else if (Theme.isBack(event))
            close(false)
        else if (Theme.isOk(event) && !event.isAutoRepeat)
            press(pad[key])
    }

    Rectangle {
        anchors.fill: parent
        color: "#c0000000"
        MouseArea { anchors.fill: parent; onClicked: root.close(false) }
    }
    Rectangle {
        anchors.centerIn: parent
        width: 380
        height: content.height + 48
        radius: 12
        color: Theme.panel
        border.color: Theme.line
        MouseArea { anchors.fill: parent }

        Column {
            id: content
            anchors.horizontalCenter: parent.horizontalCenter
            y: 24
            width: parent.width - 48
            spacing: 14
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: !root.creating ? qsTr("Введите PIN-код") : root.first ? qsTr("Повторите PIN-код") : qsTr("Придумайте PIN-код")
                color: Theme.text
                font.pixelSize: Theme.title
                font.bold: true
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.problem || (root.creating ? qsTr("Раздел 18+ только для совершеннолетних. Без PIN-кода его каналы не видны.")
                                                     : qsTr("Раздел 18+ защищён"))
                color: root.problem ? Theme.danger : Theme.dim
                font.pixelSize: Theme.normal
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 18
                Repeater {
                    model: 4
                    Rectangle {
                        required property int index
                        width: 18
                        height: 18
                        radius: 9
                        color: index < root.pin.length ? Theme.accent : "transparent"
                        border.width: 2
                        border.color: index < root.pin.length ? Theme.accent : Theme.dim
                    }
                }
            }
            Grid {
                anchors.horizontalCenter: parent.horizontalCenter
                columns: 3
                spacing: 8
                Repeater {
                    model: root.pad
                    Rectangle {
                        required property string modelData
                        required property int index
                        width: 84
                        height: 52
                        radius: 8
                        color: root.key === index ? Theme.accent : Theme.raised
                        border.width: root.key === index ? 2 : 0
                        border.color: Theme.focus
                        Text {
                            anchors.centerIn: parent
                            text: parent.modelData
                            color: Theme.text
                            font.pixelSize: Theme.title
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: { root.key = parent.index; root.press(parent.modelData) }
                        }
                    }
                }
            }
        }
    }
}
