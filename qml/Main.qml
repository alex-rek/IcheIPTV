// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import IcheIPTV

ApplicationWindow {
    id: root
    width: 1280
    height: 720
    minimumWidth: 960
    minimumHeight: 600
    visible: true
    title: playing.name ? playing.name + " — IcheIPTV" : "IcheIPTV"
    color: Theme.background

    property bool startFullscreen: false
    property string view: "channels"   // channels | guide | sources
    property bool playerOpen: false    // the player covers the window
    property var playing: ({})         // Library.channel() of the current channel
    property string playError: ""
    property int retries: 0
    property string typedNumber: ""

    // A live channel arrives no faster than it is shown, so a reserve can only be made by starting later.
    readonly property var bufferModes: [
        { id: "small", title: qsTr("малый"), wait: 1, prefill: false, megabytes: 48 },
        { id: "normal", title: qsTr("обычный"), wait: 3, prefill: false, megabytes: 96 },
        { id: "large", title: qsTr("большой"), wait: 8, prefill: true, megabytes: 160 },
        { id: "huge", title: qsTr("максимальный"), wait: 20, prefill: true, megabytes: 320 }
    ]
    property int bufferMode: 1

    readonly property int headerHeight: 74
    readonly property int margin: 24
    readonly property int previewWidth: Math.round(Math.max(340, width * 0.33))
    readonly property int previewHeight: Math.round(previewWidth * 9 / 16)

    Component.onCompleted: {
        if (startFullscreen || library.setting("fullscreen", "false") === "true")
            visibility = Window.FullScreen
        player.volume = Number(library.setting("volume", 100))
        applyBuffer(Math.max(0, bufferModes.findIndex(m => m.id === library.setting("buffer", "normal"))))
        openView(library.sources.length ? "channels" : "sources")
    }
    onClosing: {
        library.setSetting("volume", Math.round(player.volume))
        library.setSetting("fullscreen", visibility === Window.FullScreen ? "true" : "false")
    }

    function openView(name) {
        view = name
        currentView().enter()
    }
    function currentView() {
        return view === "guide" ? guideView : view === "sources" ? sourcesView : channelsView
    }
    function play(index) {
        const channel = library.channel(index)
        if (channel.index === undefined)
            return
        playing = channel
        retries = 0
        startStream()
        library.markWatched(index)
        library.setSetting("lastChannel", channel.key)
    }
    function startStream() {
        playError = ""
        retryTimer.stop()
        // If the best quality alone does not play, every second attempt leaves the choice to the player.
        player.play(playing.url, playing.userAgent, playing.referrer, retries % 2 === 0)
    }
    function streamBroke() {
        stableTimer.stop()
        if (playing.index === undefined)
            return
        if (retries < 4) {
            ++retries
            playError = qsTr("Нет сигнала, переподключаюсь…")
            retryTimer.restart()
        } else {
            player.stop()
            playError = qsTr("Канал не открывается")
        }
    }
    function applyBuffer(index) {
        bufferMode = index
        const mode = bufferModes[index]
        player.setBuffer(mode.wait, mode.prefill, mode.megabytes)
    }
    function nextBuffer() {
        applyBuffer((bufferMode + 1) % bufferModes.length)
        library.setSetting("buffer", bufferModes[bufferMode].id)
        retries = 0
        bufferRestart.restart()
    }
    // A press on the channel that is already on opens the full player.
    function choose(index) {
        if (playing.index === index && !playError)
            openPlayer()
        else
            play(index)
    }
    function openPlayer() {
        if (playing.index === undefined)
            return
        playerOpen = true
        overlay.enter()
    }
    function closePlayer() {
        playerOpen = false
        currentView().enter()
    }
    function zap(step) {
        const model = library.channels
        if (!model.count)
            return
        const row = model.rowOf(playing.index === undefined ? -1 : playing.index)
        play(model.indexAt(row < 0 ? 0 : (row + step + model.count) % model.count))
    }
    function typeDigit(event) {
        if (event.key < Qt.Key_0 || event.key > Qt.Key_9 || event.modifiers & ~Qt.KeypadModifier)
            return false
        typedNumber = (typedNumber + (event.key - Qt.Key_0)).slice(-5)
        numberTimer.restart()
        return true
    }
    function toggleFavorite(index) {
        if (index === undefined || index < 0)
            return
        library.toggleFavorite(index)
        toast.show(library.channel(index).favorite ? qsTr("Добавлено в избранное") : qsTr("Убрано из избранного"))
        if (playing.index === index)
            playing = library.channel(index)
    }
    function toggleWindow() {
        visibility = visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
    }
    function changeVolume(step) {
        player.volume = Math.max(0, Math.min(100, Math.round(player.volume) + step))
        toast.show(qsTr("Громкость %1%").arg(Math.round(Math.max(0, Math.min(100, player.volume)))))
    }

    Library {
        id: library
        // Indexes may differ after a refresh; the running channel is found again by its key.
        onChannelsLoaded: {
            if (root.playing.index === undefined)
                return
            const index = indexByKey(root.playing.key)
            if (index >= 0) {
                root.playing = channel(index)
            } else if (!loading) {
                player.stop()
                retryTimer.stop()
                root.playing = {}
                root.playError = ""
            }
        }
        onSourcesChanged: {
            player.stop()
            retryTimer.stop()
            root.playing = {}
            root.playError = ""
        }
    }

    Timer {
        id: retryTimer
        interval: 2000
        onTriggered: root.startStream()
    }
    Timer { // the stream restarts once, after the last press of the button
        id: bufferRestart
        interval: 1200
        onTriggered: if (root.playing.index !== undefined) root.startStream()
    }
    Timer { // no data for too long although the connection is not reported as broken
        interval: (25 + root.bufferModes[root.bufferMode].wait) * 1000
        running: player.buffering && !player.paused && !root.playError
        onTriggered: root.streamBroke()
    }
    Timer { // the stream has been running for a while, so the next break counts from zero
        id: stableTimer
        interval: 15000
        onTriggered: root.retries = 0
    }
    Timer {
        id: numberTimer
        interval: 1500
        onTriggered: {
            const index = Number(root.typedNumber) - 1
            root.typedNumber = ""
            if (index >= 0 && index < library.channelCount) {
                root.play(index)
                channelsView.reveal(index)
            } else {
                toast.show(qsTr("Нет канала с таким номером"))
            }
        }
    }

    Item {
        id: browser
        anchors.fill: parent
        visible: !root.playerOpen
        enabled: visible

        Row {
            id: tabs
            x: root.margin
            y: 16
            spacing: 8
            Text {
                height: 42
                verticalAlignment: Text.AlignVCenter
                rightPadding: 16
                text: "IcheIPTV"
                color: Theme.text
                font.pixelSize: Theme.title
                font.bold: true
            }
            Repeater {
                id: tabButtons
                model: [
                    { id: "channels", title: qsTr("Каналы") },
                    { id: "guide", title: qsTr("Программа") },
                    { id: "sources", title: qsTr("Плейлисты") }
                ]
                Btn {
                    required property var modelData
                    required property int index
                    text: modelData.title
                    checked: root.view === modelData.id
                    onClicked: root.openView(modelData.id)
                    Keys.onDownPressed: root.currentView().enter()
                    Keys.onRightPressed: index < 2 ? tabButtons.itemAt(index + 1).forceActiveFocus()
                                                   : search.visible && search.forceActiveFocus()
                    Keys.onLeftPressed: if (index > 0) tabButtons.itemAt(index - 1).forceActiveFocus()
                    Keys.onPressed: event => {
                        if (!Theme.isBack(event) && event.key !== Qt.Key_Backspace)
                            return
                        event.accepted = true
                        if (root.view === "channels")
                            exitDialog.open()
                        else
                            root.openView("channels")
                    }
                }
            }
        }

        Field {
            id: search
            anchors.left: tabs.right
            anchors.leftMargin: 16
            anchors.right: clock.left
            anchors.rightMargin: 16
            y: 16
            visible: root.view !== "sources"
            placeholderText: qsTr("Поиск канала")
            submitOnDone: true
            onTextChanged: searchDelay.restart()
            onAccepted: {
                searchDelay.stop()
                library.channels.search = text
                root.currentView().enter()
            }
            Keys.onDownPressed: root.currentView().enter()
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Left && cursorPosition === 0) {
                    tabButtons.itemAt(2).forceActiveFocus()
                    event.accepted = true
                } else if (Theme.isBack(event)) {
                    root.clearSearch()
                    root.currentView().enter()
                    event.accepted = true
                }
            }
            Timer {
                id: searchDelay
                interval: 200
                onTriggered: library.channels.search = search.text
            }
        }

        Text {
            id: clock
            anchors.right: parent.right
            anchors.rightMargin: root.margin
            y: 16
            height: 42
            verticalAlignment: Text.AlignVCenter
            color: Theme.text
            font.pixelSize: Theme.title
            Timer {
                interval: 1000
                running: true
                repeat: true
                triggeredOnStart: true
                onTriggered: clock.text = Qt.formatTime(new Date(), "HH:mm")
            }
        }

        ChannelsView {
            id: channelsView
            anchors.fill: parent
            anchors.topMargin: root.headerHeight
            visible: root.view === "channels"
            library: library
            app: root
        }
        GuideView {
            id: guideView
            anchors.fill: parent
            anchors.topMargin: root.headerHeight
            visible: root.view === "guide"
            library: library
            app: root
        }
        SourcesView {
            id: sourcesView
            anchors.fill: parent
            anchors.topMargin: root.headerHeight
            visible: root.view === "sources"
            library: library
            app: root
        }
    }

    function openKeyboard(field) {
        keyboard.open(field)
    }
    function focusHeader() {
        tabButtons.itemAt(view === "guide" ? 1 : view === "sources" ? 2 : 0).forceActiveFocus()
    }
    function clearSearch() {
        search.clear()
        library.channels.search = ""
    }

    // One player for both the preview and the full view, so switching between them does not restart the stream.
    Rectangle {
        color: "black"
        visible: root.playerOpen || root.view !== "sources"
        x: root.playerOpen ? 0 : root.width - root.margin - width
        y: root.playerOpen ? 0 : root.headerHeight
        width: root.playerOpen ? root.width : root.previewWidth
        height: root.playerOpen ? root.height : root.previewHeight

        MpvObject {
            id: player
            anchors.fill: parent
            onPlaybackStarted: {
                root.playError = ""
                stableTimer.restart()
            }
            onPlaybackFailed: root.streamBroke()
        }
        BusyIndicator {
            id: busy
            anchors.centerIn: parent
            running: player.buffering && !root.playError
            palette.dark: Theme.text
        }
        Text {
            anchors.top: busy.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            visible: busy.running && player.bufferPercent > 0 && player.bufferPercent < 100
            text: qsTr("Буферизация %1%").arg(player.bufferPercent)
            color: Theme.text
            style: Text.Outline
            styleColor: "black"
            font.pixelSize: root.playerOpen ? Theme.large : Theme.small
        }
        Text {
            anchors.centerIn: parent
            width: parent.width - 32
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            visible: text !== ""
            text: root.playError || (root.playing.index === undefined ? qsTr("Выберите канал") : "")
            color: Theme.dim
            font.pixelSize: root.playerOpen ? Theme.title : Theme.normal
        }
        MouseArea {
            anchors.fill: parent
            enabled: !root.playerOpen
            cursorShape: Qt.PointingHandCursor
            onClicked: root.openPlayer()
        }
    }

    PlayerOverlay {
        id: overlay
        anchors.fill: parent
        visible: root.playerOpen
        enabled: visible
        library: library
        player: player
        app: root
    }

    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 32
        visible: root.typedNumber !== ""
        width: number.implicitWidth + 40
        height: number.implicitHeight + 16
        radius: 8
        color: "#d0000000"
        Text {
            id: number
            anchors.centerIn: parent
            text: root.typedNumber
            color: Theme.text
            font.pixelSize: 48
        }
    }

    Rectangle {
        id: toast
        function show(message) {
            toastText.text = message
            toastTimer.restart()
        }
        anchors.horizontalCenter: parent.horizontalCenter
        y: 32
        visible: toastTimer.running
        width: toastText.implicitWidth + 40
        height: toastText.implicitHeight + 20
        radius: 8
        color: "#d0000000"
        Text {
            id: toastText
            anchors.centerIn: parent
            color: Theme.text
            font.pixelSize: Theme.large
        }
        Timer { id: toastTimer; interval: 1800 }
    }

    Keyboard {
        id: keyboard
        anchors.fill: parent
    }
    ExitDialog {
        id: exitDialog
        anchors.fill: parent
        onCancelled: root.focusHeader()
    }

    Shortcut { sequence: "F11"; onActivated: root.toggleWindow() }
}
