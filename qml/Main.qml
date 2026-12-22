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
    property string view: "channels"   // channels | guide | sources | catalog | settings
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

    // How text subtitles look. mpv = options of the player, the rest is for the sample in the settings.
    readonly property var subtitleColors: [
        { id: "white", title: qsTr("белый"), color: "#FFFFFF" },
        { id: "yellow", title: qsTr("жёлтый"), color: "#FFE14D" },
        { id: "green", title: qsTr("зелёный"), color: "#7CF27C" },
        { id: "cyan", title: qsTr("голубой"), color: "#7FE0FF" }
    ]
    readonly property var subtitleBacks: [
        { id: "none", title: qsTr("нет, только контур"), color: "#00000000", mpv: { "sub-border-style": "outline-and-shadow", "sub-back-color": "#00000000", "sub-shadow-offset": "0" } },
        { id: "half", title: qsTr("полупрозрачная"), color: "#90000000", mpv: { "sub-border-style": "background-box", "sub-back-color": "#90000000", "sub-shadow-offset": "6" } },
        { id: "black", title: qsTr("чёрная"), color: "#FF000000", mpv: { "sub-border-style": "background-box", "sub-back-color": "#FF000000", "sub-shadow-offset": "6" } }
    ]
    readonly property var subtitlePlaces: [
        { id: "bottom", title: qsTr("внизу"), top: false, position: 100 },
        { id: "low", title: qsTr("чуть выше"), top: false, position: 88 },
        { id: "raised", title: qsTr("ещё выше"), top: false, position: 74 },
        { id: "middle", title: qsTr("посередине"), top: false, position: 58 },
        { id: "top", title: qsTr("вверху"), top: true, position: 100 }
    ]
    property var subtitleColor: subtitleColors[0]
    property var subtitleBack: subtitleBacks[0]
    property var subtitlePlace: subtitlePlaces[0]

    readonly property int headerHeight: 74
    readonly property int margin: 24
    readonly property int previewWidth: Math.round(Math.max(340, width * 0.33))
    readonly property int previewHeight: Math.round(previewWidth * 9 / 16)

    Component.onCompleted: {
        if (startFullscreen || library.setting("fullscreen", "false") === "true")
            visibility = Window.FullScreen
        const saved = (list, key) => list.find(c => c.id === library.setting(key, "")) || list[0]
        subtitleColor = saved(subtitleColors, "subtitleColor")
        subtitleBack = saved(subtitleBacks, "subtitleBack")
        subtitlePlace = saved(subtitlePlaces, "subtitlePlace")
        styleSubtitles()
        player.subtitles = library.setting("subtitles", "false") === "true"
        applyBuffer(Math.max(0, bufferModes.findIndex(m => m.id === library.setting("buffer", "normal"))))
        resume = library.setting("resume", "true") === "true"
        openView(library.sources.length ? "channels" : "sources")
        const last = library.indexByKey(library.setting("lastChannel", ""))
        if (resume && library.channel(last).index !== undefined) {
            library.channels.group = library.setting("lastGroup", "")
            play(last)
            openPlayer()
        }
    }
    onClosing: {
        library.setSetting("fullscreen", visibility === Window.FullScreen ? "true" : "false")
    }

    property bool resume: true // begin with the last channel
    function setResume(on) {
        resume = on
        library.setSetting("resume", on ? "true" : "false")
    }

    function openView(name) {
        view = name
        currentView().enter()
    }
    function currentView() {
        return ({ guide: guideView, sources: sourcesView, catalog: catalogView, settings: settingsView })[view] || channelsView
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
        library.setSetting("lastGroup", library.channels.group)
    }
    function startStream() {
        playError = ""
        retryTimer.stop()
        // If the best quality alone does not play, every second attempt leaves the choice to the player.
        player.play(playing.url, playing.userAgent, playing.referrer, retries % 2 === 0,
                    Proxy.mode === "all" || Proxy.mode === "selected" && playing.proxied)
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
    function styleSubtitles() {
        player.setOption("sub-color", subtitleColor.color)
        for (const name in subtitleBack.mpv)
            player.setOption(name, subtitleBack.mpv[name])
        player.setOption("sub-align-y", subtitlePlace.top ? "top" : "bottom")
        player.setOption("sub-pos", String(subtitlePlace.position))
    }
    // key: subtitleColor, subtitleBack or subtitlePlace
    function setSubtitleStyle(key, choice) {
        root[key] = choice
        library.setSetting(key, choice.id)
        styleSubtitles()
    }
    // With the translation on, the subtitles are read ahead of the picture and shown by translatedText below.
    function followSubtitles() {
        const track = player.subtitleTrack
        const pictures = ["hdmv_pgs_subtitle", "dvb_subtitle", "dvd_subtitle", "xsub"].includes(track.codec)
        Translator.reset(track.id !== undefined && !pictures, track.lang || "")
    }
    // Closed captions travel inside the picture, so they are not known any earlier than it.
    readonly property int subtitleLead: Translator.active && player.subtitleTrack.codec !== "eia_608" ? Translator.leadMs : 0
    onSubtitleLeadChanged: player.setOption("sub-delay", String(-subtitleLead / 1000))

    function toggleSubtitles() {
        player.subtitles = !player.subtitles
        library.setSetting("subtitles", player.subtitles ? "true" : "false")
    }
    readonly property bool subtitles: player.subtitles
    function stopPlaying() {
        player.stop()
        retryTimer.stop()
        stableTimer.stop()
        playing = {}
        playError = ""
        if (playerOpen)
            closePlayer()
    }
    function askPin(create, done) {
        pinDialog.open(create, done)
    }
    function notify(message) {
        toast.show(message)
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
        if (playing.index !== undefined)
            channelsView.reveal(playing.index)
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
    function toggleProxied(index) {
        library.toggleProxied(index)
        const channel = library.channel(index)
        toast.show(!channel.proxied ? Proxy.mode === "all" ? qsTr("Отметка снята, но прокси включён для всех каналов") : qsTr("Канал идёт без прокси")
                   : Proxy.mode === "off" ? qsTr("Канал отмечен, но прокси выключен в настройках") : qsTr("Канал идёт через прокси"))
        if (playing.index !== index)
            return
        playing = channel
        if (Proxy.mode === "selected") {
            retries = 0
            startStream()
        }
    }
    function toggleHidden(index) {
        library.toggleHidden(index)
        toast.show(library.channel(index).hidden ? qsTr("Канал скрыт. Он в группе «Скрытые»") : qsTr("Канал снова в списке"))
        if (playing.index === index)
            playing = library.channel(index)
    }
    function openChannelMenu(index) {
        channelMenu.open(index)
    }
    function toggleWindow() {
        visibility = visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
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

    Connections {
        target: library
        function onAdultChanged() {
            if (root.playing.adult && !library.adultUnlocked)
                root.stopPlaying()
        }
    }
    Connections {
        target: Translator
        function onActiveChanged() {
            player.setOption("sub-visibility", Translator.active ? "no" : "yes")
        }
    }
    Binding {
        target: Translator
        property: "paused"
        value: player.paused || player.buffering
    }
    Connections {
        target: Proxy
        function onChanged() {
            if (library.error)
                library.reload()
            if (root.playing.index !== undefined) {
                root.retries = 0
                bufferRestart.restart()
            }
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
            if (index >= 0 && index < library.channelCount && library.channel(index).hidden) {
                toast.show(qsTr("Канал скрыт из списка"))
            } else if (index >= 0 && index < library.channelCount) {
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
                    { id: "sources", title: qsTr("Плейлисты") },
                    { id: "settings", title: qsTr("Настройки") }
                ]
                Btn {
                    required property var modelData
                    required property int index
                    text: modelData.title
                    checked: root.view === modelData.id || root.view === "catalog" && modelData.id === "sources"
                    onClicked: root.openView(modelData.id)
                    Keys.onDownPressed: root.currentView().enter()
                    Keys.onRightPressed: index < tabButtons.count - 1 ? tabButtons.itemAt(index + 1).forceActiveFocus()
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
            visible: root.view === "channels" || root.view === "guide"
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
                    tabButtons.itemAt(tabButtons.count - 1).forceActiveFocus()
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
        CatalogView {
            id: catalogView
            anchors.fill: parent
            anchors.topMargin: root.headerHeight
            visible: root.view === "catalog"
            library: library
            app: root
        }
        SettingsView {
            id: settingsView
            anchors.fill: parent
            anchors.topMargin: root.headerHeight
            visible: root.view === "settings"
            library: library
            app: root
        }
    }

    function openKeyboard(field) {
        keyboard.open(field)
    }
    function focusHeader() {
        tabButtons.itemAt(({ guide: 1, sources: 2, catalog: 2, settings: 3 })[view] || 0).forceActiveFocus()
    }
    function clearSearch() {
        search.clear()
        library.channels.search = ""
    }

    // One player for both the preview and the full view, so switching between them does not restart the stream.
    Rectangle {
        color: "black"
        visible: root.playerOpen || root.view === "channels" || root.view === "guide"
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
            onPlaybackRefused: reason => {
                stableTimer.stop()
                root.playError = reason
            }
            onSubtitleTrackChanged: root.followSubtitles()
            onSubtitleText: text => Translator.feed(text, Math.min(root.subtitleLead, bufferedSeconds * 1000))
        }
        Rectangle {
            readonly property var place: root.subtitlePlace
            readonly property real edge: parent.height * 0.03
            visible: Translator.active && Translator.text !== "" && !busy.running
            anchors.horizontalCenter: parent.horizontalCenter
            y: {
                if (place.top)
                    return edge
                const bottom = (parent.height - edge) * place.position / 100
                return (root.playerOpen && overlay.shown ? Math.min(bottom, overlay.panelTop) : bottom) - height
            }
            width: translatedText.width + translatedText.font.pixelSize * 0.6
            height: translatedText.height + translatedText.font.pixelSize * 0.2
            color: root.subtitleBack.color
            Text {
                id: translatedText
                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.parent.width * 0.86)
                text: Translator.text
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: root.subtitleColor.color
                style: root.subtitleBack.id === "none" ? Text.Outline : Text.Normal
                styleColor: "black"
                font.pixelSize: Math.max(9, parent.parent.height * 0.046)
            }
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

    ChannelMenu {
        id: channelMenu
        anchors.fill: parent
        library: library
        app: root
    }
    PinDialog {
        id: pinDialog
        anchors.fill: parent
        library: library
    }

    Shortcut { sequence: "F11"; onActivated: root.toggleWindow() }
}
