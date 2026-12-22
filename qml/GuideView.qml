// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import IcheIPTV

// Timetable: channels down, time across. "cursor" is the moment selected in the current row.
FocusScope {
    id: root
    required property Library library
    required property var app

    readonly property real slot: 30 * 60000
    readonly property real span: 6 * slot
    readonly property int nameWidth: 220
    readonly property real pixelsPerMs: (grid.width - nameWidth - 8) / span
    property real pageStart: 0
    property real cursor: 0
    property real now: Date.now()

    readonly property int selected: grid.currentItem ? grid.currentItem.channelIndex : -1
    readonly property var selectedProgramme: library.epgRevision > 0 && selected >= 0 // re-read on every new guide
        ? library.programmes(selected, cursor, cursor + 1)[0] || null : null

    function goNow() {
        now = Date.now()
        cursor = now
        pageStart = Math.floor(now / slot) * slot
    }
    function enter() {
        goNow()
        const row = app.playing.index === undefined ? -1 : library.channels.rowOf(app.playing.index)
        if (row >= 0)
            grid.currentIndex = row
        if (grid.count)
            grid.forceActiveFocus()
        else
            app.focusHeader()
    }
    function move(direction) {
        const p = selectedProgramme
        let t = direction > 0 ? (p ? p.stop : (Math.floor(cursor / slot) + 1) * slot)
                              : (p ? p.start : Math.floor(cursor / slot) * slot) - 1
        const first = Math.floor(now / slot) * slot
        t = Math.max(t, first)
        if (t > now + 4 * 24 * 3600000)
            return
        cursor = t
        while (cursor >= pageStart + span - slot)
            pageStart += 2 * slot
        while (cursor < pageStart)
            pageStart = Math.max(first, pageStart - 2 * slot)
    }
    function choose() {
        const p = selectedProgramme
        if (p && p.start > now) // a future programme cannot be watched yet; show the channel itself
            goNow()
        app.choose(selected)
    }

    Timer {
        interval: 30000
        running: root.visible
        repeat: true
        onTriggered: root.now = Date.now()
    }

    Column {
        x: root.app.margin
        width: parent.width - root.app.previewWidth - root.app.margin * 3
        height: root.app.previewHeight
        spacing: 10
        clip: true
        Text {
            width: parent.width
            text: root.library.channelCount >= 0 ? root.library.channel(root.selected).name || "" : ""
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: Theme.dim
            font.pixelSize: Theme.normal
        }
        Text {
            width: parent.width
            text: root.selectedProgramme ? root.selectedProgramme.title : qsTr("Нет данных о передаче")
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            color: Theme.text
            font.pixelSize: Theme.title
            font.bold: true
        }
        Text {
            visible: !!root.selectedProgramme
            text: root.selectedProgramme ? Theme.date(root.selectedProgramme.start, "d MMMM") + ", "
                  + Theme.time(root.selectedProgramme.start) + " – " + Theme.time(root.selectedProgramme.stop) : ""
            color: Theme.accent
            font.pixelSize: Theme.normal
        }
        Text {
            width: parent.width
            text: root.selectedProgramme ? root.selectedProgramme.description : root.library.epgStatus
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 5
            elide: Text.ElideRight
            color: Theme.dim
            font.pixelSize: Theme.normal
        }
    }

    Item {
        id: ruler
        x: root.app.margin
        y: root.app.previewHeight + 12
        width: grid.width
        height: 30
        Text {
            text: Theme.date(root.pageStart, "ddd, d MMMM")
            color: Theme.text
            font.pixelSize: Theme.normal
        }
        Repeater {
            model: 6
            Text {
                required property int index
                x: root.nameWidth + index * root.slot * root.pixelsPerMs + 6
                text: Theme.time(root.pageStart + index * root.slot)
                color: Theme.dim
                font.pixelSize: Theme.normal
            }
        }
    }

    ListView {
        highlightMoveDuration: 0 // the default speed cannot keep up with thousands of rows
        id: grid
        x: root.app.margin
        anchors.top: ruler.bottom
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        width: parent.width - root.app.margin * 2
        clip: true
        spacing: 3
        boundsBehavior: Flickable.StopAtBounds
        model: root.library.channels
        ScrollBar.vertical: ScrollBar {}

        Connections {
            target: root.library.channels
            function onModelAboutToBeReset() { grid.keepRow = grid.currentIndex }
            function onModelReset() { Qt.callLater(grid.restoreRow) }
            function onFilterChanged() { grid.keepRow = 0 }
        }
        property int keepRow: 0
        function restoreRow() {
            if (count && currentIndex < 0)
                currentIndex = Math.max(0, Math.min(keepRow, count - 1))
        }

        delegate: Item {
            id: line
            required property int index
            required property int channelIndex
            required property string name
            required property string logo
            readonly property bool current: ListView.isCurrentItem
            readonly property var programmes: root.library.epgRevision > 0 && root.visible
                ? root.library.programmes(channelIndex, root.pageStart, root.pageStart + root.span) : []
            width: ListView.view.width - 8
            height: 52

            Rectangle {
                width: root.nameWidth - 4
                height: parent.height
                radius: 6
                color: root.app.playing.index === line.channelIndex ? "#1d4566" : line.current ? Theme.raised : Theme.panel
                Logo {
                    id: lineLogo
                    x: 6
                    anchors.verticalCenter: parent.verticalCenter
                    width: 50
                    height: 38
                    source: line.logo
                    name: line.name
                }
                Text {
                    anchors.left: lineLogo.right
                    anchors.right: parent.right
                    anchors.margins: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: line.name
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: Theme.small
                }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: mouse => {
                        grid.forceActiveFocus()
                        grid.currentIndex = line.index
                        if (mouse.button === Qt.RightButton) {
                            root.app.openChannelMenu(line.channelIndex)
                            return
                        }
                        root.app.choose(line.channelIndex)
                    }
                }
            }
            Rectangle { // no data
                x: root.nameWidth
                width: parent.width - x
                height: parent.height
                radius: 6
                color: Theme.panel
                border.width: line.current && grid.activeFocus && !root.selectedProgramme ? 2 : 0
                border.color: Theme.focus
            }
            Item {
                x: root.nameWidth
                width: parent.width - x
                height: parent.height
                clip: true
                Repeater {
                    model: line.programmes
                    Rectangle {
                        id: cell
                        required property var modelData
                        readonly property real from: Math.max(modelData.start, root.pageStart)
                        readonly property real to: Math.min(modelData.stop, root.pageStart + root.span)
                        readonly property bool chosen: line.current && root.cursor >= modelData.start && root.cursor < modelData.stop
                        x: (from - root.pageStart) * root.pixelsPerMs
                        width: Math.max(2, (to - from) * root.pixelsPerMs - 3)
                        height: parent.height
                        radius: 6
                        color: chosen ? Theme.accent : modelData.start <= root.now && modelData.stop > root.now ? Theme.line : Theme.raised
                        border.width: chosen && grid.activeFocus ? 2 : 0
                        border.color: Theme.focus
                        Text {
                            anchors.fill: parent
                            anchors.margins: 6
                            visible: width > 14
                            text: cell.modelData.title
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                            color: Theme.text
                            font.pixelSize: Theme.small
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                grid.forceActiveFocus()
                                grid.currentIndex = line.index
                                root.cursor = Math.max(cell.modelData.start, root.pageStart)
                            }
                            onDoubleClicked: root.choose()
                        }
                    }
                }
            }
        }

        Rectangle { // the present moment
            parent: grid
            x: root.nameWidth + (root.now - root.pageStart) * root.pixelsPerMs
            visible: root.now >= root.pageStart && root.now < root.pageStart + root.span && grid.count > 0
            width: 2
            height: grid.height
            color: Theme.danger
        }

        OkHold {
            id: hold
            onTapped: if (root.selected >= 0) root.choose()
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
            const page = Math.max(1, Math.floor(height / 55) - 1)
            if (Theme.isOk(event)) {
                hold.press(event)
            } else if (event.key === Qt.Key_Right) {
                root.move(1)
            } else if (event.key === Qt.Key_Left) {
                root.move(-1)
            } else if (event.key === Qt.Key_Up && currentIndex <= 0) {
                root.app.focusHeader()
            } else if (event.key === Qt.Key_PageDown) {
                currentIndex = Math.min(count - 1, currentIndex + page)
            } else if (event.key === Qt.Key_PageUp) {
                currentIndex = Math.max(0, currentIndex - page)
            } else if (event.key === Qt.Key_Home) {
                root.goNow()
            } else if (Theme.isBack(event) || event.key === Qt.Key_Backspace) {
                root.app.openView("channels")
            } else if (event.key === Qt.Key_Menu) {
                root.app.openChannelMenu(root.selected)
            } else if (Theme.letter(event) === "d") {
                root.app.toggleFavorite(root.selected)
            } else if (Theme.letter(event) === "f") {
                root.app.toggleWindow()
            } else {
                return
            }
            event.accepted = true
        }
    }

    Text {
        anchors.centerIn: grid
        visible: !grid.count
        text: root.library.loading ? qsTr("Загружается плейлист…") : qsTr("Нет каналов")
        color: Theme.dim
        font.pixelSize: Theme.large
    }
}
