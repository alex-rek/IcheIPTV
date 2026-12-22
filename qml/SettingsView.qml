// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import IcheIPTV

FocusScope {
    id: root
    required property Library library
    required property var app

    property string proxyMode: Proxy.mode
    property string proxyType: Proxy.type
    property string problem: ""
    property bool removingPin: false

    function enter() {
        bufferButton.forceActiveFocus()
    }
    function saveProxy() {
        problem = Proxy.save(proxyMode, proxyType, hostField.text, portField.text, userField.text, passwordField.text)
        if (problem) {
            hostField.forceActiveFocus()
            return
        }
        hostField.text = Proxy.host
        portField.text = Proxy.port || ""
        Proxy.test()
    }

    // Up and down go to the first item of the next row of the page.
    function step(down) {
        const rowOf = item => Math.round(item.mapToItem(content, 0, item.height / 2).y)
        const start = root.Window.activeFocusItem
        const y = rowOf(start)
        let found = null
        for (let item = start.nextItemInFocusChain(down), i = 0; item && item !== start && i < 60; item = item.nextItemInFocusChain(down), ++i) {
            const row = rowOf(item)
            if (row === y && !found)
                continue
            if (found ? row !== rowOf(found) : down ? row < y : row > y || row < 0)
                break
            found = item
            if (down)
                break
        }
        if (found)
            found.forceActiveFocus()
        else if (down)
            flick.contentY = Math.max(0, flick.contentHeight - flick.height)
        else
            app.focusHeader()
    }

    component Heading: Text {
        topPadding: 10
        color: Theme.text
        font.pixelSize: Theme.title
        font.bold: true
    }
    component Choice: Row {
        id: choice
        property string title
        property var options
        property string value
        signal chosen(var option)
        spacing: 8
        Text {
            width: 150
            height: 42
            verticalAlignment: Text.AlignVCenter
            text: choice.title
            color: Theme.dim
            font.pixelSize: Theme.normal
        }
        Repeater {
            model: choice.options
            Btn {
                required property var modelData
                text: modelData.title
                checked: choice.value === modelData.id
                onClicked: choice.chosen(modelData)
            }
        }
    }
    component Note: Text {
        width: content.width
        wrapMode: Text.Wrap
        color: Theme.dim
        font.pixelSize: Theme.normal
    }

    // A remote has no Tab key: up and down change rows, left and right walk through everything on the page.
    Keys.onPressed: event => {
        if (Theme.isBack(event)) {
            app.focusHeader()
        } else if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
            step(event.key === Qt.Key_Down)
        } else if (event.key === Qt.Key_Right || event.key === Qt.Key_Left) {
            const right = event.key === Qt.Key_Right
            if (!(right ? testButton : bufferButton).activeFocus)
                root.Window.activeFocusItem.nextItemInFocusChain(right).forceActiveFocus()
        } else {
            return
        }
        event.accepted = true
    }

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.margins: root.app.margin
        anchors.topMargin: 8
        contentHeight: content.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        readonly property Item focused: root.Window.activeFocusItem
        onFocusedChanged: {
            if (!root.visible || !root.activeFocus || !focused)
                return
            const y = focused.mapToItem(content, 0, 0).y
            contentY = Math.max(0, Math.min(Math.max(0, contentHeight - height),
                                            Math.max(y + focused.height + 60 - height, Math.min(contentY, y - 90))))
        }

        Column {
            id: content
            width: Math.min(parent.width - 16, 860)
            spacing: 12

            Heading { text: qsTr("Воспроизведение"); topPadding: 0 }
            Row {
                spacing: 8
                Btn {
                    id: bufferButton
                    text: qsTr("Буфер: %1").arg(root.app.bufferModes[root.app.bufferMode].title)
                    onClicked: root.app.nextBuffer()
                }
                Btn {
                    text: root.app.visibility === Window.FullScreen ? qsTr("Показывать в окне") : qsTr("Во весь экран")
                    onClicked: root.app.toggleWindow()
                }
            }
            Choice {
                title: qsTr("При запуске")
                options: [{ id: "on", title: qsTr("Включать последний канал") }, { id: "off", title: qsTr("Показывать список") }]
                value: root.app.resume ? "on" : "off"
                onChosen: option => root.app.setResume(option.id === "on")
            }
            Note { text: qsTr("Если каналы заикаются, выберите буфер больше: канал будет включаться дольше, но идти ровнее.") }

            Heading { text: qsTr("Субтитры") }
            Choice {
                title: qsTr("По умолчанию")
                options: [{ id: "off", title: qsTr("Выключены") }, { id: "on", title: qsTr("Включены") }]
                value: root.app.subtitles ? "on" : "off"
                onChosen: option => { if (option.id !== value) root.app.toggleSubtitles() }
            }
            Choice {
                title: qsTr("Цвет")
                options: root.app.subtitleColors
                value: root.app.subtitleColor.id
                onChosen: option => root.app.setSubtitleStyle("subtitleColor", option)
            }
            Choice {
                title: qsTr("Подложка")
                options: root.app.subtitleBacks
                value: root.app.subtitleBack.id
                onChosen: option => root.app.setSubtitleStyle("subtitleBack", option)
            }
            Choice {
                title: qsTr("Высота")
                options: root.app.subtitlePlaces
                value: root.app.subtitlePlace.id
                onChosen: option => root.app.setSubtitleStyle("subtitlePlace", option)
            }
            Choice {
                visible: Translator.available
                title: qsTr("Перевод")
                options: [{ id: "off", title: qsTr("Выключен") }, { id: "on", title: qsTr("С английского на русский") }]
                value: Translator.enabled ? "on" : "off"
                onChosen: option => {
                    if (option.id === "on" && Translator.state === "failed")
                        Translator.retry()
                    Translator.enabled = option.id === "on"
                }
            }
            Note {
                visible: Translator.available
                color: Translator.state === "failed" ? Theme.danger : Theme.dim
                text: Translator.state === "downloading" ? qsTr("Скачивается языковая модель: %1%").arg(Translator.progress)
                    : Translator.state === "failed" ? Translator.error
                    : Translator.enabled ? qsTr("Машинный перевод, возможны ошибки. Он работает на этом компьютере, субтитры никуда не отправляются.")
                    : qsTr("Машинный перевод английских субтитров. При включении один раз скачивается языковая модель, 35 МБ.")
            }
            Rectangle { // a sample
                width: 384
                height: 216
                radius: 6
                gradient: Gradient {
                    GradientStop { position: 0; color: "#8fb4d8" }
                    GradientStop { position: 0.6; color: "#c9d3c0" }
                    GradientStop { position: 1; color: "#5d7a4c" }
                }
                Rectangle {
                    readonly property var place: root.app.subtitlePlace
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: place.top ? 12 : (parent.height - 12) * place.position / 100 - height
                    width: sample.width + 12
                    height: sample.height + 4
                    color: root.app.subtitleBack.color
                    Text {
                        id: sample
                        anchors.centerIn: parent
                        text: qsTr("Так выглядят субтитры")
                        color: root.app.subtitleColor.color
                        style: root.app.subtitleBack.id === "none" ? Text.Outline : Text.Normal
                        styleColor: "black"
                        font.pixelSize: 15
                    }
                }
            }
            Note { text: qsTr("Субтитры есть не у всех каналов. Если они приходят картинкой, как часто бывает в эфирном вещании, цвет и подложку задаёт сам канал.") }

            Heading { text: qsTr("Защита 18+") }
            Note {
                text: !root.library.hasPin ? qsTr("Каналы и плейлисты 18+ скрыты. Чтобы их открыть, нужно задать PIN-код. Если компьютером пользуются дети, задайте его сами заранее.")
                    : root.library.adultUnlocked ? qsTr("Раздел 18+ открыт до выхода из программы.")
                    : root.library.hiddenCount > 0 ? qsTr("Раздел 18+ закрыт. В текущем плейлисте скрыто каналов: %1.").arg(root.library.hiddenCount)
                    : qsTr("Раздел 18+ закрыт: его каналы и плейлисты не видны ни в списках, ни в поиске.")
            }
            Row {
                spacing: 8
                Btn {
                    text: !root.library.hasPin ? qsTr("Задать PIN-код") : root.library.adultUnlocked ? qsTr("Закрыть сейчас") : qsTr("Открыть 18+")
                    onClicked: root.library.adultUnlocked ? root.library.lockAdult() : root.app.askPin(false, null)
                }
                Btn {
                    visible: root.library.adultUnlocked
                    text: qsTr("Сменить PIN-код")
                    onClicked: root.app.askPin(true, () => root.app.notify(qsTr("PIN-код изменён")))
                }
                Btn {
                    visible: root.library.adultUnlocked
                    danger: root.removingPin
                    text: danger ? qsTr("Точно убрать?") : qsTr("Убрать PIN-код")
                    onActiveFocusChanged: if (!activeFocus) root.removingPin = false
                    onClicked: {
                        if (!root.removingPin) {
                            root.removingPin = true
                            return
                        }
                        bufferButton.forceActiveFocus()
                        root.library.removePin()
                    }
                }
            }

            Heading { text: qsTr("Прокси-сервер") }
            Choice {
                title: qsTr("Режим")
                options: [{ id: "off", title: qsTr("Выключен") }, { id: "all", title: qsTr("Включён для всех") },
                          { id: "selected", title: qsTr("Для выбранных каналов") }]
                value: root.proxyMode
                onChosen: option => {
                    root.proxyMode = option.id
                    if (option.id === "off" || Proxy.host) // nothing else to fill in
                        root.saveProxy()
                }
            }
            Choice {
                visible: root.proxyMode !== "off"
                title: qsTr("Тип")
                options: [{ id: "http", title: "HTTP" }, { id: "socks5", title: "SOCKS5" }]
                value: root.proxyType
                onChosen: option => root.proxyType = option.id
            }
            Row {
                visible: root.proxyMode !== "off"
                width: parent.width
                spacing: 8
                Field {
                    id: hostField
                    latin: true
                    width: parent.width - 168
                    text: Proxy.host
                    placeholderText: qsTr("Адрес сервера")
                    onAccepted: portField.forceActiveFocus()
                }
                Field {
                    id: portField
                    latin: true
                    width: 160
                    text: Proxy.port || ""
                    placeholderText: qsTr("Порт")
                    inputMethodHints: Qt.ImhDigitsOnly
                    onAccepted: userField.forceActiveFocus()
                }
            }
            Row {
                visible: root.proxyMode !== "off"
                width: parent.width
                spacing: 8
                Field {
                    id: userField
                    latin: true
                    width: (parent.width - 8) / 2
                    text: Proxy.user
                    placeholderText: qsTr("Логин (если нужен)")
                    onAccepted: passwordField.forceActiveFocus()
                }
                Field {
                    id: passwordField
                    latin: true
                    width: (parent.width - 8) / 2
                    text: Proxy.password
                    echoMode: TextInput.Password
                    placeholderText: qsTr("Пароль (если нужен)")
                    onAccepted: root.saveProxy()
                }
            }
            Row {
                spacing: 12
                Btn {
                    id: testButton
                    checked: true
                    text: qsTr("Сохранить и проверить")
                    onClicked: root.saveProxy()
                }
                Text {
                    height: 42
                    verticalAlignment: Text.AlignVCenter
                    text: root.problem || Proxy.testResult || (root.proxyMode !== Proxy.mode || root.proxyType !== Proxy.type ? qsTr("Изменения ещё не сохранены") : "")
                    color: root.problem || (Proxy.testResult && !Proxy.testing && !Proxy.testPassed) ? Theme.danger : Proxy.testPassed ? Theme.text : Theme.dim
                    font.pixelSize: Theme.normal
                }
            }
            Note {
                text: root.proxyMode === "selected"
                    ? qsTr("Через прокси идут только отмеченные каналы. Чтобы отметить канал, удерживайте на нём OK и выберите «Через прокси». Плейлисты, телепрограмма и логотипы загружаются напрямую.")
                    : qsTr("Через прокси идут плейлисты, телепрограмма, логотипы и каналы http и https.")
            }
            Note {
                text: qsTr("Каналы UDP, RTMP и SRT, а также адреса домашней сети всегда открываются напрямую.")
            }

            Heading { text: qsTr("О программе") }
            Note { text: qsTr("IcheIPTV %1 · Artic Fox Apps · лицензия GPL-3.0").arg(Qt.application.version) }
        }
    }
}
