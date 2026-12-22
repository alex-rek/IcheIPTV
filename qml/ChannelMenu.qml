// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import IcheIPTV

// What can be done with a channel; opens on a long press of OK.
FocusScope {
    id: root
    required property Library library
    required property var app
    property var channel: ({})
    property int current: 0
    property var before: null // had the focus
    visible: false
    enabled: visible

    // A favourite from another playlist is not in this one's list, so there is nothing to hide.
    readonly property var actions: channel.foreign ? allActions.slice(0, 2) : allActions
    readonly property var allActions: [
        { title: channel.favorite ? qsTr("Убрать из избранного") : qsTr("Добавить в избранное"), mark: channel.favorite ? "★" : "☆" },
        { title: qsTr("Через прокси"), mark: channel.proxied ? "✓" : "" },
        { title: channel.hidden ? qsTr("Вернуть в список") : qsTr("Скрыть из списка"), mark: "" }
    ]

    function open(index) {
        const chosen = library.channel(index)
        if (chosen.index === undefined)
            return
        before = root.Window.activeFocusItem
        channel = chosen
        current = 0
        visible = true
        forceActiveFocus()
    }
    function close() {
        visible = false
        if (before)
            before.forceActiveFocus()
    }
    function run(action) {
        const index = channel.index
        close()
        if (action === 0)
            app.toggleFavorite(index)
        else if (action === 1)
            app.toggleProxied(index)
        else
            app.toggleHidden(index)
    }

    // The key that opened the menu is still down: its repeats must not press anything.
    Keys.onPressed: event => {
        event.accepted = true
        if (event.key === Qt.Key_Up)
            current = (current + actions.length - 1) % actions.length
        else if (event.key === Qt.Key_Down)
            current = (current + 1) % actions.length
        else if (Theme.isBack(event) || event.key === Qt.Key_Backspace || event.key === Qt.Key_Menu && !event.isAutoRepeat)
            close()
        else if (Theme.isOk(event) && !event.isAutoRepeat)
            run(current)
    }

    Connections { // the playlist was refreshed under the menu: indexes may differ now
        target: root.library
        enabled: root.visible
        function onChannelsLoaded() { root.close() }
    }

    Rectangle {
        anchors.fill: parent
        color: "#b0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onClicked: root.close() }
    }
    Rectangle {
        anchors.centerIn: parent
        width: 440
        height: items.height + 40
        radius: 12
        color: Theme.panel
        border.color: Theme.line
        MouseArea { anchors.fill: parent }

        Column {
            id: items
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 6
            Text {
                width: parent.width
                bottomPadding: 8
                text: root.channel.name || ""
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font.pixelSize: Theme.large
                font.bold: true
            }
            Repeater {
                model: root.actions
                Rectangle {
                    required property var modelData
                    required property int index
                    width: parent.width
                    height: 50
                    radius: 8
                    color: root.current === index ? Theme.accent : Theme.raised
                    border.width: root.current === index ? 2 : 0
                    border.color: Theme.focus
                    Text {
                        x: 16
                        height: parent.height
                        verticalAlignment: Text.AlignVCenter
                        text: parent.modelData.title
                        color: Theme.text
                        font.pixelSize: Theme.normal
                    }
                    Text {
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        height: parent.height
                        verticalAlignment: Text.AlignVCenter
                        text: parent.modelData.mark
                        color: Theme.text
                        font.pixelSize: Theme.large
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        onEntered: root.current = parent.index
                        onClicked: root.run(parent.index)
                    }
                }
            }
        }
    }
}
