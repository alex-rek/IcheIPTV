// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import IcheIPTV

FocusScope {
    id: root
    required property Library library
    required property var app

    function enter() {
        if (channelList.count) {
            if (channelList.currentIndex < 0)
                channelList.currentIndex = 0
            channelList.forceActiveFocus()
        } else {
            groupList.waiting = library.loading
            groupList.forceActiveFocus()
        }
    }
    function reveal(index) {
        const row = library.channels.rowOf(index)
        if (row >= 0)
            channelList.currentIndex = row
    }

    function afterLoad() {
        groupList.checkGroup()
        channelList.restoreRow()
        const running = app.playing.index !== undefined
        const last = running ? app.playing.index : library.indexByKey(library.setting("lastChannel", ""))
        if (last >= 0 && (!running || app.playerOpen)) {
            reveal(last)
            channelList.positionViewAtIndex(channelList.currentIndex, ListView.Center)
        }
        if (visible && !app.playerOpen && groupList.activeFocus && groupList.waiting)
            enter()
    }

    readonly property int selected: channelList.currentItem ? channelList.currentItem.channelIndex : -1

    ListView {
        highlightMoveDuration: 0 // the default speed cannot keep up with thousands of rows
        id: groupList
        x: root.app.margin
        width: 220
        height: parent.height - 16
        clip: true
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        model: root.library.groups
        ScrollBar.vertical: ScrollBar {}
        // Rebuilding the list after a refresh would jump back to the top.
        onModelChanged: checkGroup()
        function checkGroup() {
            const i = root.library.groups.findIndex(g => g.id === root.library.channels.group)
            if (i < 0 && !root.library.loading) // the group of the last channel is not known before the playlist is
                root.library.channels.group = ""
            currentIndex = Math.max(0, i)
        }
        property bool waiting: false // has the focus only because there are no channels yet

        function open(index) {
            currentIndex = index
            root.app.clearSearch()
            root.library.channels.group = model[index].id
            channelList.keepRow = 0
            channelList.currentIndex = channelList.count ? 0 : -1
            channelList.positionViewAtBeginning()
        }

        delegate: Rectangle {
            required property var modelData
            required property int index
            readonly property bool open: root.library.channels.group === modelData.id && !root.library.channels.search
            width: ListView.view.width - 8
            height: 42
            radius: 8
            color: open ? Theme.accent : groupMouse.containsMouse ? Theme.raised : "transparent"
            border.width: ListView.isCurrentItem && groupList.activeFocus ? 2 : 0
            border.color: Theme.focus
            Text {
                anchors.left: parent.left
                anchors.right: count.left
                anchors.margins: 12
                anchors.verticalCenter: parent.verticalCenter
                text: parent.modelData.name
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font.pixelSize: Theme.normal
            }
            Text {
                id: count
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: parent.modelData.count >= 0 ? parent.modelData.count : ""
                color: parent.open ? Theme.text : Theme.dim
                font.pixelSize: Theme.small
            }
            MouseArea {
                id: groupMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: { groupList.forceActiveFocus(); groupList.open(parent.index) }
            }
        }
        // The group under the cursor is open at once.
        Keys.onPressed: event => {
            waiting = waiting && Theme.isOk(event) // an early OK still means the channels
            if (event.key === Qt.Key_Down || event.key === Qt.Key_Up && currentIndex > 0) {
                const next = currentIndex + (event.key === Qt.Key_Down ? 1 : -1)
                if (next < count)
                    open(next)
            } else if (Theme.isOk(event)) {
                if (root.library.channels.search)
                    open(currentIndex)
                if (channelList.count)
                    channelList.forceActiveFocus()
            } else if (event.key === Qt.Key_Right && channelList.count) {
                channelList.forceActiveFocus()
            } else if (event.key === Qt.Key_Up && currentIndex === 0 || Theme.isBack(event) || event.key === Qt.Key_Backspace) {
                root.app.focusHeader()
            } else {
                return
            }
            event.accepted = true
        }
    }

    ListView {
        highlightMoveDuration: 0 // the default speed cannot keep up with thousands of rows
        id: channelList
        anchors.left: groupList.right
        anchors.leftMargin: 12
        anchors.right: details.left
        anchors.rightMargin: 16
        height: parent.height - 16
        clip: true
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        model: root.library.channels
        ScrollBar.vertical: ScrollBar {}

        property int keepRow: 0
        Connections {
            target: root.library.channels
            function onModelAboutToBeReset() { channelList.keepRow = channelList.currentIndex }
            // Later, because the view resets its own index in response to the same signal.
            function onModelReset() { Qt.callLater(channelList.restoreRow) }
            function onFilterChanged() { Qt.callLater(channelList.startRow) }
        }
        // Another group or search: begin at the running channel if it is there, otherwise at the top.
        function startRow() {
            const playing = root.app.playing.index === undefined || root.library.channels.search
                ? -1 : root.library.channels.rowOf(root.app.playing.index)
            currentIndex = count ? Math.max(0, playing) : -1
        }
        function restoreRow() {
            if (count && currentIndex < 0)
                currentIndex = Math.max(0, Math.min(keepRow, count - 1))
            if (!count && activeFocus)
                groupList.forceActiveFocus()
        }
        Connections {
            target: root.library
            function onChannelsLoaded() {
                Qt.callLater(root.afterLoad)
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
            required property bool proxied
            required property string nowTitle
            required property double nowProgress
            readonly property bool isPlaying: root.app.playing.index === channelIndex
            width: ListView.view.width - 8
            height: 62
            radius: 8
            color: isPlaying ? "#1d4566" : ListView.isCurrentItem ? Theme.raised : rowMouse.containsMouse ? Theme.panel : "transparent"
            border.width: ListView.isCurrentItem && channelList.activeFocus ? 2 : 0
            border.color: Theme.focus

            Text {
                id: numberText
                x: 6
                width: 44
                anchors.verticalCenter: parent.verticalCenter
                horizontalAlignment: Text.AlignRight
                text: row.number > 0 ? row.number : ""
                color: Theme.dim
                font.pixelSize: Theme.small
            }
            Logo {
                id: logoItem
                anchors.left: numberText.right
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 64
                height: 46
                source: row.logo
                name: row.name
            }
            Column {
                anchors.left: logoItem.right
                anchors.leftMargin: 12
                anchors.right: proxyMark.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3
                Text {
                    width: parent.width
                    text: row.name
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: Theme.normal
                }
                Text {
                    width: parent.width
                    visible: text !== ""
                    text: row.nowTitle
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.dim
                    font.pixelSize: Theme.small
                }
                Rectangle {
                    visible: row.nowTitle !== ""
                    width: parent.width
                    height: 3
                    radius: 1
                    color: Theme.line
                    Rectangle { width: parent.width * row.nowProgress; height: 3; radius: 1; color: Theme.accent }
                }
            }
            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse => {
                    channelList.forceActiveFocus()
                    channelList.currentIndex = row.index
                    if (mouse.button === Qt.RightButton)
                        root.app.openChannelMenu(row.channelIndex)
                    else if (!row.isPlaying)
                        root.app.play(row.channelIndex)
                }
                onDoubleClicked: mouse => { if (mouse.button === Qt.LeftButton) root.app.openPlayer() }
            }
            Text {
                id: proxyMark
                anchors.right: star.left
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: row.proxied && Proxy.mode === "selected" ? qsTr("прокси") : ""
                color: Theme.accent
                font.pixelSize: Theme.small
            }
            Text {
                id: star
                anchors.right: parent.right
                width: 40
                height: parent.height
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                opacity: row.favorite || rowMouse.containsMouse || starMouse.containsMouse || row.ListView.isCurrentItem ? 1 : 0
                text: row.favorite ? "★" : "☆"
                color: row.favorite ? Theme.star : Theme.dim
                font.pixelSize: 22
                MouseArea {
                    id: starMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.app.toggleFavorite(row.channelIndex)
                }
            }
        }

        OkHold {
            id: hold
            onTapped: if (root.selected >= 0) root.app.choose(root.selected)
            onHeld: root.app.openChannelMenu(root.selected)
        }
        onActiveFocusChanged: hold.cancel()
        Keys.onReleased: event => {
            if (Theme.isOk(event)) {
                hold.release(event)
                event.accepted = true
            }
        }
        Keys.onPressed: event => {
            const page = Math.max(1, Math.floor(height / 64) - 1)
            if (Theme.isOk(event)) {
                hold.press(event)
            } else if (Theme.isBack(event) || event.key === Qt.Key_Backspace) {
                if (root.library.channels.search)
                    root.app.clearSearch()
                else
                    groupList.forceActiveFocus()
            } else if (event.key === Qt.Key_Right) {
                root.app.openPlayer() // the preview is on the right
            } else if (event.key === Qt.Key_Left) {
                groupList.forceActiveFocus()
            } else if (event.key === Qt.Key_Up && currentIndex <= 0) {
                root.app.focusHeader()
            } else if (event.key === Qt.Key_PageDown) {
                currentIndex = Math.min(count - 1, currentIndex + page)
            } else if (event.key === Qt.Key_PageUp) {
                currentIndex = Math.max(0, currentIndex - page)
            } else if (event.key === Qt.Key_Home) {
                currentIndex = 0
            } else if (event.key === Qt.Key_End) {
                currentIndex = count - 1
            } else if (event.key === Qt.Key_Menu) {
                root.app.openChannelMenu(root.selected)
            } else if (Theme.letter(event) === "d") {
                root.app.toggleFavorite(root.selected)
            } else if (Theme.letter(event) === "f") {
                root.app.toggleWindow()
            } else if (!root.app.typeDigit(event)) {
                return
            }
            event.accepted = true
        }
    }

    Column {
        anchors.centerIn: channelList
        width: channelList.width - 40
        spacing: 16
        visible: !channelList.count
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.dim
            font.pixelSize: Theme.large
            text: root.library.loading ? qsTr("Загружается плейлист…")
                : !root.library.sources.length ? qsTr("Плейлистов пока нет. Выберите готовый или добавьте свой на вкладке «Плейлисты».")
                : root.library.channels.search ? qsTr("Ничего не найдено")
                : root.library.error && !root.library.channelCount ? root.library.error
                : root.library.hiddenCount > 0 && !root.library.visibleCount ? qsTr("Каналы этого плейлиста скрыты защитой 18+. Открыть их можно в настройках.")
                : root.library.channelCount > 0 && !root.library.visibleCount ? qsTr("Все каналы скрыты. Вернуть их можно в группе «Скрытые»")
                : root.library.channels.group === "*fav" ? qsTr("Чтобы добавить канал в избранное, удерживайте на нём OK (Enter) или нажмите на звёздочку")
                : qsTr("Здесь пока пусто")
        }
    }

    Item {
        id: details
        anchors.right: parent.right
        anchors.rightMargin: root.app.margin
        width: root.app.previewWidth
        height: parent.height - 16

        // The conditions tie the calls to the properties that announce new data. A bare read of the property
        // is not enough: the QML compiler removes it.
        readonly property var channel: root.library.channelCount >= 0 ? root.library.channel(root.selected) : ({})
        readonly property var schedule: root.library.epgRevision > 0 ? root.library.upcoming(root.selected, 12) : []

        Text {
            id: channelTitle
            y: root.app.previewHeight + 14
            width: parent.width
            text: details.channel.name || ""
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: Theme.text
            font.pixelSize: Theme.large
            font.bold: true
        }
        ListView {
            highlightMoveDuration: 0 // the default speed cannot keep up with thousands of rows
            anchors.top: channelTitle.bottom
            anchors.topMargin: 10
            anchors.bottom: status.top
            anchors.bottomMargin: 8
            width: parent.width
            clip: true
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            model: details.schedule
            delegate: Column {
                id: entry
                required property var modelData
                required property int index
                readonly property bool now: modelData.start <= Date.now()
                width: ListView.view.width
                spacing: 4
                Text {
                    width: parent.width
                    text: Theme.time(entry.modelData.start) + "  " + entry.modelData.title
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: entry.now ? Theme.text : Theme.dim
                    font.pixelSize: Theme.normal
                    font.bold: entry.now
                }
                Text {
                    width: parent.width
                    visible: entry.now && text !== ""
                    text: entry.modelData.description
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: 4
                    elide: Text.ElideRight
                    color: Theme.dim
                    font.pixelSize: Theme.small
                }
            }
        }
        Text {
            id: status
            anchors.bottom: parent.bottom
            width: parent.width
            wrapMode: Text.Wrap
            color: root.library.error ? Theme.danger : Theme.dim
            font.pixelSize: Theme.small
            text: root.library.error || root.library.epgStatus
        }
    }
}
