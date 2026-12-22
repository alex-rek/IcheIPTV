// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// On-screen keyboard for a remote. Arrows walk over the keys, OK types, Back closes. A real keyboard keeps working.
FocusScope {
    id: root
    property var field: null
    property string layout: "en"
    property bool shift: false
    property int row: 0
    property int column: 0
    signal closed(bool done)

    visible: field !== null
    enabled: visible

    readonly property var letters: ({
        en: ["1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._/"],
        ru: ["1234567890-", "йцукенгшщзх", "фывапролджэ", "ячсмитьбюъё"],
        symbols: ["1234567890", ":/.-_?=&%#", "@+*!~,;'\"|", "()[]{}<>$\\"]
    })
    readonly property var keyRows: {
        const rows = letters[layout].map(line => line.split("").map(c => ({ text: shift ? c.toUpperCase() : c, type: shift ? c.toUpperCase() : c })))
        const bottom = [
            { text: qsTr("Аа"), action: "shift", on: shift },
            { text: layout === "ru" ? "EN" : "РУ", action: "language" },
            { text: "#+=", action: "symbols", on: layout === "symbols" },
            { text: qsTr("Пробел"), type: " " },
            { text: "◀", action: "left" },
            { text: "▶", action: "right" },
            { text: qsTr("Стереть"), action: "erase" },
            { text: qsTr("Готово"), action: "done" }
        ]
        if (field && field.latin)
            bottom.splice(3, 0, { text: "http://", type: "http://" })
        rows.push(bottom)
        return rows
    }

    function open(target) {
        layout = target.latin ? "en" : "ru"
        shift = false
        row = 1
        column = 0
        field = target
        forceActiveFocus()
    }
    function close(done) {
        const target = field
        field = null
        if (target)
            target.forceActiveFocus()
        closed(done)
        if (done && target && target.submitOnDone)
            target.accepted()
    }
    function press(key) {
        if (key.type) {
            field.insert(field.cursorPosition, key.type)
            shift = false
        } else if (key.action === "shift") {
            shift = !shift
        } else if (key.action === "language") {
            layout = layout === "ru" ? "en" : "ru"
        } else if (key.action === "symbols") {
            layout = layout === "symbols" ? (field.latin ? "en" : "ru") : "symbols"
        } else if (key.action === "left") {
            field.cursorPosition = Math.max(0, field.cursorPosition - 1)
        } else if (key.action === "right") {
            field.cursorPosition = Math.min(field.length, field.cursorPosition + 1)
        } else if (key.action === "erase") {
            erase()
        } else {
            close(true)
        }
    }
    function erase() {
        if (field.cursorPosition > 0)
            field.remove(field.cursorPosition - 1, field.cursorPosition)
    }
    // Rows differ in length, so keep the place on the screen rather than the number.
    function moveRow(step) {
        const next = (row + step + keyRows.length) % keyRows.length
        const share = (column + 0.5) / keyRows[row].length
        column = Math.min(keyRows[next].length - 1, Math.floor(share * keyRows[next].length))
        row = next
    }

    Keys.onPressed: event => {
        event.accepted = true // nothing may leak to the page underneath
        const length = keyRows[row].length
        if (Theme.isOk(event)) {
            const key = keyRows[row][column]
            if (!event.isAutoRepeat || key.action === "erase" || key.action === "left" || key.action === "right")
                press(key)
        } else if (event.key === Qt.Key_Left) {
            column = (column - 1 + length) % length
        } else if (event.key === Qt.Key_Right) {
            column = (column + 1) % length
        } else if (event.key === Qt.Key_Up) {
            moveRow(-1)
        } else if (event.key === Qt.Key_Down) {
            moveRow(1)
        } else if (Theme.isBack(event)) {
            close(false)
        } else if (event.key === Qt.Key_Backspace) {
            erase()
        } else if (event.matches(StandardKey.Paste)) {
            field.paste()
        } else if (event.text >= " " && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier))) {
            field.insert(field.cursorPosition, event.text)
        }
    }

    MouseArea { // a click outside closes
        anchors.fill: parent
        onClicked: root.close(false)
    }
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: content.height + 32
        color: Theme.panel
        border.color: Theme.line
        MouseArea { anchors.fill: parent }

        Column {
            id: content
            anchors.horizontalCenter: parent.horizontalCenter
            y: 16
            width: Math.min(parent.width - 48, 900)
            spacing: 6

            Rectangle {
                width: parent.width
                height: 48
                radius: 8
                color: Theme.raised
                clip: true
                Text {
                    id: typed
                    readonly property string value: root.field ? root.field.displayText : "" // dots for a password
                    readonly property int cursor: root.field ? root.field.cursorPosition : 0
                    // Long addresses scroll so that the cursor stays in sight.
                    x: Math.min(12, parent.width - 24 - before.advanceWidth)
                    anchors.verticalCenter: parent.verticalCenter
                    text: value || (root.field ? root.field.placeholderText : "")
                    textFormat: Text.PlainText
                    color: value ? Theme.text : Theme.dim
                    font.pixelSize: Theme.large
                    TextMetrics {
                        id: before
                        font: typed.font
                        text: typed.value.substring(0, typed.cursor)
                    }
                    Rectangle {
                        x: before.advanceWidth
                        width: 2
                        height: parent.height
                        color: Theme.accent
                    }
                }
            }
            Repeater {
                model: root.keyRows
                Row {
                    id: line
                    required property var modelData
                    required property int index
                    spacing: 6
                    Repeater {
                        model: line.modelData
                        Rectangle {
                            id: key
                            required property var modelData
                            required property int index
                            readonly property bool current: root.row === line.index && root.column === index
                            width: (content.width - 6 * (line.modelData.length - 1)) / line.modelData.length
                            height: 48
                            radius: 8
                            color: current ? Theme.accent : modelData.on ? Theme.line : Theme.raised
                            border.width: current ? 2 : 0
                            border.color: Theme.focus
                            Text {
                                anchors.centerIn: parent
                                text: key.modelData.text
                                textFormat: Text.PlainText
                                color: Theme.text
                                font.pixelSize: Theme.large
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    root.row = line.index
                                    root.column = key.index
                                    root.press(key.modelData)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
