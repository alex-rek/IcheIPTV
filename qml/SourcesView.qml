// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import IcheIPTV

FocusScope {
    id: root
    required property Library library
    required property var app

    property string editing: ""   // id of the source in the form, "" for a new one
    property string removing: ""  // id waiting for the second press
    property string problem: ""

    function enter() {
        removing = ""
        if (library.sources.length)
            nameField.forceActiveFocus()
        else
            catalogButton.forceActiveFocus()
    }
    function edit(source) {
        editing = source ? source.id : ""
        nameField.text = source ? source.name : ""
        locationField.text = source ? source.location : ""
        epgField.text = source ? source.epgUrl : ""
        agentField.text = source ? source.userAgent : ""
        problem = ""
        nameField.forceActiveFocus()
    }
    function save() {
        problem = library.saveSource(editing, nameField.text, locationField.text, epgField.text, agentField.text)
        if (problem) {
            locationField.forceActiveFocus()
            return
        }
        edit(null)
        app.openView("channels")
    }

    // A remote has no Tab key: up and down walk through everything on the page.
    Keys.onPressed: event => {
        const down = event.key === Qt.Key_Down || event.key === Qt.Key_Right
        const up = event.key === Qt.Key_Up || event.key === Qt.Key_Left
        if (Theme.isBack(event)) {
            if (library.sources.length)
                app.openView("channels")
        } else if (up && catalogButton.activeFocus) {
            app.focusHeader()
        } else if (down || up) {
            const item = root.Window.activeFocusItem
            const next = item ? item.nextItemInFocusChain(down) : null
            if (next)
                next.forceActiveFocus()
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
                                            Math.max(y + focused.height + 12 - height, Math.min(contentY, y - 40))))
        }

        Column {
            id: content
            width: Math.min(parent.width - 16, 860)
            spacing: 12

            Row {
                spacing: 12
                Btn {
                    id: catalogButton
                    checked: true
                    text: qsTr("Каталог по странам")
                    onClicked: root.app.openView("catalog")
                }
                Text {
                    height: 42
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Готовые публичные плейлисты")
                    color: Theme.dim
                    font.pixelSize: Theme.normal
                }
            }
            Text {
                topPadding: 8
                text: root.editing ? qsTr("Изменить плейлист") : qsTr("Новый плейлист")
                color: Theme.text
                font.pixelSize: Theme.title
                font.bold: true
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Ссылка M3U/M3U8 от вашего провайдера или файл с диска.")
                color: Theme.dim
                font.pixelSize: Theme.normal
            }
            Field {
                id: nameField
                width: parent.width
                placeholderText: qsTr("Название (необязательно)")
                onAccepted: locationField.forceActiveFocus()
            }
            Row {
                width: parent.width
                spacing: 8
                Field {
                    id: locationField
                    latin: true
                    width: parent.width - fileButton.width - 8
                    placeholderText: qsTr("Ссылка на плейлист или путь к файлу")
                    onAccepted: root.save()
                }
                Btn {
                    id: fileButton
                    text: qsTr("Файл…")
                    onClicked: fileDialog.open()
                }
            }
            Field {
                id: epgField
                latin: true
                width: parent.width
                placeholderText: qsTr("Ссылка на телепрограмму XMLTV (если пусто, берётся из плейлиста)")
                onAccepted: root.save()
            }
            Field {
                id: agentField
                latin: true
                width: parent.width
                placeholderText: qsTr("User-Agent (только если его требует провайдер)")
                onAccepted: root.save()
            }
            Text {
                width: parent.width
                visible: text !== ""
                wrapMode: Text.Wrap
                text: root.problem
                color: Theme.danger
                font.pixelSize: Theme.normal
            }
            Row {
                spacing: 8
                Btn {
                    text: root.editing ? qsTr("Сохранить") : qsTr("Добавить")
                    checked: true
                    onClicked: root.save()
                }
                Btn {
                    visible: root.editing !== ""
                    text: qsTr("Отмена")
                    onClicked: root.edit(null)
                }
            }

            Item { width: 1; height: 8 }
            Text {
                visible: root.library.sources.length > 0
                text: qsTr("Мои плейлисты")
                color: Theme.text
                font.pixelSize: Theme.title
                font.bold: true
            }
            Repeater {
                model: root.library.sources
                Rectangle {
                    id: card
                    required property var modelData
                    readonly property bool active: root.library.activeSource === modelData.id
                    width: content.width
                    height: 116
                    radius: 10
                    color: Theme.panel
                    border.width: active ? 2 : 0
                    border.color: Theme.accent
                    Column {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 10
                        Text {
                            width: parent.width
                            text: card.modelData.name
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: Theme.text
                            font.pixelSize: Theme.large
                        }
                        Row {
                            spacing: 8
                            Btn {
                                visible: !card.active
                                text: qsTr("Смотреть")
                                onClicked: {
                                    root.library.activateSource(card.modelData.id)
                                    root.app.openView("channels")
                                }
                            }
                            Btn {
                                visible: card.active
                                enabled: !root.library.loading
                                text: root.library.loading ? qsTr("Обновляется…") : qsTr("Обновить")
                                onClicked: root.library.reload()
                            }
                            Btn {
                                text: qsTr("Изменить")
                                onClicked: root.edit(card.modelData)
                            }
                            Btn {
                                danger: root.removing === card.modelData.id
                                text: danger ? qsTr("Точно удалить?") : qsTr("Удалить")
                                onActiveFocusChanged: if (!activeFocus && danger) root.removing = ""
                                onClicked: {
                                    if (!danger) {
                                        root.removing = card.modelData.id
                                        return
                                    }
                                    const id = card.modelData.id
                                    root.removing = ""
                                    if (root.editing === id)
                                        root.edit(null)
                                    nameField.forceActiveFocus()
                                    root.library.removeSource(id)
                                }
                            }
                            Text {
                                visible: card.active
                                height: 42
                                verticalAlignment: Text.AlignVCenter
                                leftPadding: 8
                                text: root.library.error || qsTr("Каналов: %1").arg(root.library.visibleCount)
                                color: root.library.error ? Theme.danger : Theme.dim
                                font.pixelSize: Theme.small
                            }
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Выберите плейлист")
        nameFilters: [qsTr("Плейлисты (*.m3u *.m3u8)"), qsTr("Все файлы (*)")]
        onAccepted: {
            locationField.text = root.library.localPath(selectedFile)
            locationField.forceActiveFocus()
        }
    }
}
