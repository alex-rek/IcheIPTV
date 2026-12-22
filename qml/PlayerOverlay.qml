// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import IcheIPTV

// Keys and the information panel of the full player. The panel shows itself on a channel change and hides again.
// Right goes to its buttons and walks along them, left opens the list of channels.
FocusScope {
    id: root
    required property Library library
    required property MpvObject player
    required property var app

    property bool shown: false
    readonly property real panelTop: height - panel.height - 48 // subtitles stay above it
    readonly property var channel: app.playing
    readonly property var schedule: library.epgRevision > 0 && channel.index !== undefined ? library.upcoming(channel.index, 2) : []
    readonly property var current: schedule.length && schedule[0].start <= Date.now() ? schedule[0] : null
    readonly property var next: current ? schedule[1] || null : schedule[0] || null

    readonly property var audioTracks: player.tracks.filter(t => t.type === "audio")
    readonly property var subTracks: player.tracks.filter(t => t.type === "sub")
    readonly property var aspects: [
        { title: qsTr("авто"), ratio: "-1", crop: "0" },
        { title: "16:9", ratio: "16:9", crop: "0" },
        { title: "4:3", ratio: "4:3", crop: "0" },
        { title: qsTr("обрезка"), ratio: "-1", crop: "1" }
    ]
    property int aspect: 0

    function enter() {
        side.close()
        keys.forceActiveFocus()
        show()
    }
    function show() {
        if (side.visible)
            return
        shown = true
        hideTimer.restart()
    }
    function hide() {
        shown = false
        hideTimer.stop()
        if (app.playerOpen && !side.visible) // the timer may fire after the player was closed; the list has the focus then
            keys.forceActiveFocus()
    }
    function openList() {
        shown = false
        hideTimer.stop()
        side.open()
    }
    function trackName(list, off) {
        const i = list.findIndex(t => t.selected)
        return i < 0 ? off : list[i].title || list[i].lang || String(i + 1)
    }
    function nextTrack(list, property, canBeOff) {
        const i = list.findIndex(t => t.selected) + 1
        player.setOption(property, i < list.length ? String(list[i].id) : canBeOff ? "no" : String(list[0].id))
    }
    function nextAspect() {
        aspect = (aspect + 1) % aspects.length
        player.setOption("video-aspect-override", aspects[aspect].ratio)
        player.setOption("panscan", aspects[aspect].crop)
    }

    onChannelChanged: if (visible) show()

    Timer {
        id: hideTimer
        interval: 5000
        onTriggered: root.player.paused ? restart() : root.hide()
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: root.shown ? Qt.ArrowCursor : Qt.BlankCursor
        property point last
        onPositionChanged: mouse => {
            // Resizing the player also sends a move event; only a real one counts.
            if (Math.abs(mouse.x - last.x) + Math.abs(mouse.y - last.y) > 3)
                root.show()
            last = Qt.point(mouse.x, mouse.y)
        }
        onClicked: side.visible ? side.close() : root.show()
        onDoubleClicked: root.app.toggleWindow()
    }

    Item {
        id: keys
        focus: true
        Keys.onPressed: event => {
            if (Theme.isOk(event)) {
                root.show()
                favoriteButton.forceActiveFocus()
            } else if (event.key === Qt.Key_Right) {
                root.show()
                firstButton.forceActiveFocus()
            } else if (event.key === Qt.Key_Left) {
                root.openList()
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_PageUp || event.key === Qt.Key_ChannelUp) {
                root.app.zap(event.key === Qt.Key_Up || event.key === Qt.Key_PageUp ? -1 : 1)
            } else if (event.key === Qt.Key_Down || event.key === Qt.Key_PageDown || event.key === Qt.Key_ChannelDown) {
                root.app.zap(event.key === Qt.Key_Down || event.key === Qt.Key_PageDown ? 1 : -1)
            } else if (Theme.isBack(event) || event.key === Qt.Key_Backspace) {
                root.app.closePlayer()
            } else if (!root.common(event)) {
                return
            }
            event.accepted = true
        }
    }

    function common(event) {
        const letter = Theme.letter(event)
        if (event.key === Qt.Key_Space || event.key === Qt.Key_MediaTogglePlayPause || event.key === Qt.Key_MediaPlay
                || event.key === Qt.Key_MediaPause) {
            player.togglePause()
            show()
        } else if (letter === "f") {
            app.toggleWindow()
        } else if (letter === "d" || event.key === Qt.Key_Menu) {
            app.toggleFavorite(channel.index)
            show()
        } else {
            return app.typeDigit(event)
        }
        return true
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: panel.height + 120
        visible: root.shown
        gradient: Gradient {
            GradientStop { position: 0; color: "transparent" }
            GradientStop { position: 0.4; color: "#c0000000" }
            GradientStop { position: 1; color: "#f0000000" }
        }

        Column {
            id: panel
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 32
            spacing: 14

            Row {
                width: parent.width
                spacing: 20
                Logo {
                    id: logo
                    width: 112
                    height: 80
                    source: root.channel.logo || ""
                    name: root.channel.name || ""
                }
                Column {
                    width: parent.width - logo.width - 20
                    spacing: 6
                    Text {
                        width: parent.width
                        text: (root.channel.number || "") + "  " + (root.channel.name || "")
                              + (root.player.videoSize.height > 0 ? "   ·   " + root.player.videoSize.height + "p" : "")
                              + (root.player.bufferedSeconds > 0 ? "   ·   " + qsTr("в буфере %1 с").arg(root.player.bufferedSeconds) : "")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.dim
                        font.pixelSize: Theme.large
                    }
                    Text {
                        width: parent.width
                        text: root.current ? root.current.title : ""
                        visible: text !== ""
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.text
                        font.pixelSize: Theme.title
                        font.bold: true
                    }
                    Text {
                        width: parent.width
                        text: root.next ? qsTr("Далее в %1: %2").arg(Theme.time(root.next.start)).arg(root.next.title) : ""
                        visible: text !== ""
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.dim
                        font.pixelSize: Theme.normal
                    }
                }
            }

            Row {
                width: parent.width
                spacing: 12
                visible: !!root.current
                Text {
                    id: from
                    text: root.current ? Theme.time(root.current.start) : ""
                    color: Theme.dim
                    font.pixelSize: Theme.small
                }
                Rectangle {
                    width: parent.width - from.width - to.width - 24
                    height: 5
                    radius: 2
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.line
                    Rectangle {
                        height: parent.height
                        radius: 2
                        color: Theme.accent
                        width: root.shown && root.current // recalculated each time the panel appears
                               ? parent.width * Math.min(1, (Date.now() - root.current.start) / (root.current.stop - root.current.start)) : 0
                    }
                }
                Text {
                    id: to
                    text: root.current ? Theme.time(root.current.stop) : ""
                    color: Theme.dim
                    font.pixelSize: Theme.small
                }
            }

            Flow {
                id: buttons
                width: parent.width
                spacing: 8

                Keys.onPressed: event => {
                    root.show()
                    const right = event.key === Qt.Key_Right
                    if (right || event.key === Qt.Key_Left) {
                        const visible = buttons.children.filter(b => b.visible && b.activeFocusOnTab)
                        const i = visible.findIndex(b => b.activeFocus) + (right ? 1 : -1)
                        if (i >= 0 && i < visible.length)
                            visible[i].forceActiveFocus()
                    } else if (Theme.isBack(event) || event.key === Qt.Key_Backspace) {
                        root.hide()
                    } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                        keys.forceActiveFocus()
                    } else if (!root.common(event)) {
                        return
                    }
                    event.accepted = true
                }

                Btn { id: firstButton; text: qsTr("К списку"); onClicked: root.app.closePlayer() }
                Btn { text: qsTr("Предыдущий"); onClicked: { root.show(); root.app.zap(-1) } }
                Btn { text: root.player.paused ? qsTr("Продолжить") : qsTr("Пауза"); onClicked: { root.show(); root.player.togglePause() } }
                Btn { text: qsTr("Следующий"); onClicked: { root.show(); root.app.zap(1) } }
                Btn {
                    id: favoriteButton
                    text: root.channel.favorite ? qsTr("★ В избранном") : qsTr("☆ В избранное")
                    onClicked: { root.show(); root.app.toggleFavorite(root.channel.index) }
                }
                Btn {
                    visible: root.audioTracks.length > 1
                    text: qsTr("Дорожка: %1").arg(root.trackName(root.audioTracks, "—"))
                    onClicked: { root.show(); root.nextTrack(root.audioTracks, "aid", false) }
                }
                Btn {
                    visible: root.subTracks.length > 0
                    text: qsTr("Субтитры: %1").arg(root.trackName(root.subTracks, qsTr("выкл.")))
                    onClicked: { root.show(); root.nextTrack(root.subTracks, "sid", true) }
                }
                Btn {
                    visible: Translator.available && root.player.subtitleTrack.id !== undefined
                    text: !Translator.enabled ? qsTr("Перевод: выкл.") : Translator.state === "downloading" ? qsTr("Перевод: загрузка %1%").arg(Translator.progress)
                        : Translator.state === "failed" ? qsTr("Перевод: ошибка") : Translator.state === "starting" ? qsTr("Перевод: запуск…")
                        : Translator.active ? qsTr("Перевод: русский") : qsTr("Перевод: не английский")
                    onClicked: { root.show(); Translator.enabled = !Translator.enabled }
                }
                Btn { text: qsTr("Кадр: %1").arg(root.aspects[root.aspect].title); onClicked: { root.show(); root.nextAspect() } }
                Btn {
                    text: qsTr("Буфер: %1").arg(root.app.bufferModes[root.app.bufferMode].title)
                    onClicked: { root.show(); root.app.nextBuffer() }
                }
                Btn {
                    text: root.app.visibility === Window.FullScreen ? qsTr("В окне") : qsTr("Во весь экран")
                    onClicked: { root.show(); root.app.toggleWindow() }
                }
            }
        }
    }

    ChannelPanel {
        id: side
        height: parent.height
        library: root.library
        app: root.app
        onClosed: if (root.app.playerOpen) keys.forceActiveFocus()
    }
}
