// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import IcheIPTV

// The list the channel was opened from, over the picture.
Rectangle {
    id: root
    required property Library library
    required property var app
    signal closed()

    visible: false
    enabled: visible
    width: Math.min(460, parent.width * 0.42)
    color: "#a010141b"

    function open() {
        if (!list.count) {
            app.notify(qsTr("Список пуст"))
            return
        }
        visible = true
        toPlaying()
        list.forceActiveFocus()
        idle.restart()
    }
    function close() {
        if (!visible)
            return
        visible = false
        idle.stop()
        closed()
    }
    function toPlaying() {
        const row = app.playing.index === undefined ? -1 : library.channels.rowOf(app.playing.index)
        list.currentIndex = list.count ? Math.max(0, row) : -1
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
    }
    function choose(index) {
        if (app.playing.index !== index || app.playError)
            app.play(index)
        close()
    }

    Timer {
        id: idle
        interval: 15000
        onTriggered: list.activeFocus ? root.close() : restart() // the channel menu may be open
    }
    MouseArea { // keeps clicks away from the player below
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    Text {
        id: heading
        x: 24
        y: 24
        width: parent.width - 48
        text: {
            const channels = root.library.channels
            if (channels.search)
                return qsTr("Поиск: %1").arg(channels.search)
            const group = root.library.groups.find(g => g.id === channels.group)
            return group ? group.name : qsTr("Все каналы")
        }
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.text
        font.pixelSize: Theme.large
        font.bold: true
    }

    ListView {
        id: list
        highlightMoveDuration: 0 // the default speed cannot keep up with thousands of rows
        anchors.top: heading.bottom
        anchors.topMargin: 14
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 16
        x: 12
        width: parent.width - 20
        clip: true
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        model: root.library.channels
        ScrollBar.vertical: ScrollBar {}

        Connections {
            target: root.library.channels
            enabled: root.visible
            property int keepRow: 0
            function onModelAboutToBeReset() { keepRow = list.currentIndex }
            function onModelReset() { Qt.callLater(restoreRow) }
            function restoreRow() {
                if (!list.count)
                    root.close()
                else if (list.currentIndex < 0)
                    list.currentIndex = Math.max(0, Math.min(keepRow, list.count - 1))
            }
        }

        delegate: Rectangle {
            id: row
            required property int index
            required property int channelIndex
            required property int number
            required property string name
            required property string logo
            required property bool favorite
            required property string nowTitle
            readonly property bool isPlaying: root.app.playing.index === channelIndex
            width: ListView.view.width - 8
            height: 56
            radius: 8
            color: ListView.isCurrentItem ? "#c02f8fd8" : isPlaying ? "#801d4566" : rowMouse.containsMouse ? "#60252c38" : "transparent"
            border.width: ListView.isCurrentItem && list.activeFocus ? 2 : 0
            border.color: Theme.focus

            Text {
                id: numberText
                width: 48
                height: parent.height
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                text: row.number > 0 ? row.number : ""
                color: Theme.text
                opacity: 0.7
                font.pixelSize: Theme.small
            }
            Logo {
                id: logoItem
                anchors.left: numberText.right
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 54
                height: 40
                source: row.logo
                name: row.name
            }
            Column {
                anchors.left: logoItem.right
                anchors.leftMargin: 12
                anchors.right: star.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Text {
                    width: parent.width
                    text: row.name
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: Theme.normal
                    font.bold: row.isPlaying
                }
                Text {
                    width: parent.width
                    visible: text !== ""
                    text: row.nowTitle
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    opacity: 0.75
                    font.pixelSize: Theme.small
                }
            }
            Text {
                id: star
                anchors.right: parent.right
                anchors.rightMargin: 10
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: row.favorite ? "★" : ""
                color: Theme.star
                font.pixelSize: Theme.large
            }
            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse => {
                    list.currentIndex = row.index
                    if (mouse.button === Qt.RightButton)
                        root.app.openChannelMenu(row.channelIndex)
                    else
                        root.choose(row.channelIndex)
                }
            }
        }

        readonly property int selected: currentItem ? currentItem.channelIndex : -1
        OkHold {
            id: hold
            onTapped: if (list.selected >= 0) root.choose(list.selected)
            onHeld: root.app.openChannelMenu(list.selected)
        }
        onMovementStarted: idle.restart()
        onActiveFocusChanged: hold.cancel()
        Keys.onReleased: event => {
            if (Theme.isOk(event)) {
                hold.release(event)
                event.accepted = true
            }
        }
        Keys.onPressed: event => {
            idle.restart()
            const page = Math.max(1, Math.floor(height / 58) - 1)
            if (Theme.isOk(event)) {
                hold.press(event)
            } else if (event.key === Qt.Key_Up) {
                currentIndex = Math.max(0, currentIndex - 1)
            } else if (event.key === Qt.Key_Down) {
                currentIndex = Math.min(count - 1, currentIndex + 1)
            } else if (event.key === Qt.Key_PageDown || event.key === Qt.Key_ChannelDown) {
                currentIndex = Math.min(count - 1, currentIndex + page)
            } else if (event.key === Qt.Key_PageUp || event.key === Qt.Key_ChannelUp) {
                currentIndex = Math.max(0, currentIndex - page)
            } else if (event.key === Qt.Key_Home) {
                currentIndex = 0
            } else if (event.key === Qt.Key_End) {
                currentIndex = count - 1
            } else if (event.key === Qt.Key_Right || Theme.isBack(event) || event.key === Qt.Key_Backspace) {
                root.close()
            } else if (event.key === Qt.Key_Menu) {
                root.app.openChannelMenu(selected)
            } else if (Theme.letter(event) === "d") {
                root.app.toggleFavorite(selected)
            } else if (Theme.letter(event) === "f") {
                root.app.toggleWindow()
            } else if (event.key !== Qt.Key_Left && !root.app.typeDigit(event)) {
                return
            }
            event.accepted = true
        }
    }
}
