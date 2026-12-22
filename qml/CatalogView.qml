// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import IcheIPTV

// Public playlists by country.
FocusScope {
    id: root
    required property Library library
    required property var app

    readonly property var sections: library.catalog
    readonly property var section: sections[countryList.currentIndex] || ({ code: "", name: "", lists: [] })
    readonly property bool adult: section.code === "18+"
    readonly property bool locked: adult && !library.adultUnlocked

    function enter() {
        countryList.forceActiveFocus()
    }
    function openSection() {
        if (locked)
            app.askPin(false, () => playlists.forceActiveFocus())
        else
            playlists.forceActiveFocus()
    }
    function add(list) {
        const problem = library.addFromCatalog(list, adult)
        if (problem)
            app.notify(problem)
        else
            app.openView("channels")
    }
    // Typing letters on a keyboard jumps to the country.
    property string typed: ""
    function jump(text) {
        typed += text.toLowerCase()
        typedTimer.restart()
        const i = sections.findIndex(s => s.name.toLowerCase().startsWith(typed))
        if (i >= 0)
            countryList.currentIndex = i
    }
    Timer { id: typedTimer; interval: 1200; onTriggered: root.typed = "" }

    ListView {
        id: countryList
        highlightMoveDuration: 0
        x: root.app.margin
        y: 8
        width: 340
        height: parent.height - 24
        clip: true
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        model: root.sections
        ScrollBar.vertical: ScrollBar {}
        delegate: Rectangle {
            required property var modelData
            required property int index
            readonly property bool current: ListView.isCurrentItem
            width: ListView.view.width - 8
            height: 42
            radius: 8
            color: current ? Theme.accent : countryMouse.containsMouse ? Theme.raised : "transparent"
            border.width: current && countryList.activeFocus ? 2 : 0
            border.color: Theme.focus
            Text {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                verticalAlignment: Text.AlignVCenter
                text: parent.modelData.name + (parent.modelData.code === "18+" && !root.library.adultUnlocked ? "   🔒" : "")
                elide: Text.ElideRight
                color: Theme.text
                font.pixelSize: Theme.normal
            }
            MouseArea {
                id: countryMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: {
                    countryList.forceActiveFocus()
                    countryList.currentIndex = parent.index
                    if (root.locked)
                        root.openSection()
                }
            }
        }
        Keys.onPressed: event => {
            const page = Math.max(1, Math.floor(height / 44) - 1)
            if (Theme.isBack(event) || event.key === Qt.Key_Backspace)
                root.app.openView("sources")
            else if (event.key === Qt.Key_Up && currentIndex === 0)
                root.app.focusHeader()
            else if (event.key === Qt.Key_Right || Theme.isOk(event))
                root.openSection()
            else if (event.key === Qt.Key_PageDown)
                currentIndex = Math.min(count - 1, currentIndex + page)
            else if (event.key === Qt.Key_PageUp)
                currentIndex = Math.max(0, currentIndex - page)
            else if (event.key === Qt.Key_Home)
                currentIndex = 0
            else if (event.key === Qt.Key_End)
                currentIndex = count - 1
            else if (event.text.trim() !== "" && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier)))
                root.jump(event.text)
            else
                return
            event.accepted = true
        }
    }

    Text {
        id: heading
        anchors.left: countryList.right
        anchors.leftMargin: 24
        anchors.right: parent.right
        anchors.rightMargin: root.app.margin
        y: 8
        text: root.section.name
        elide: Text.ElideRight
        color: Theme.text
        font.pixelSize: Theme.title
        font.bold: true
    }
    Text {
        id: hint
        anchors.left: heading.left
        anchors.right: heading.right
        anchors.top: heading.bottom
        anchors.topMargin: 6
        wrapMode: Text.Wrap
        text: root.locked ? qsTr("Раздел закрыт. Нажмите OK, чтобы ввести PIN-код.")
                          : qsTr("Публичные списки, которые собирают энтузиасты. Часть каналов может не работать или быть недоступна в вашей стране.")
        color: Theme.dim
        font.pixelSize: Theme.normal
    }
    ListView {
        id: playlists
        highlightMoveDuration: 0
        anchors.left: heading.left
        anchors.right: heading.right
        anchors.top: hint.bottom
        anchors.topMargin: 16
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 16
        clip: true
        spacing: 8
        boundsBehavior: Flickable.StopAtBounds
        model: root.locked ? [] : root.section.lists
        ScrollBar.vertical: ScrollBar {}
        delegate: Rectangle {
            required property var modelData
            required property int index
            readonly property bool added: root.library.sources.some(s => s.location === modelData.url)
            width: ListView.view.width - 8
            height: 78
            radius: 10
            color: listMouse.containsMouse ? Theme.raised : Theme.panel
            border.width: ListView.isCurrentItem && playlists.activeFocus ? 2 : 0
            border.color: Theme.focus
            Column {
                anchors.left: parent.left
                anchors.right: action.left
                anchors.margins: 14
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Text {
                    width: parent.width
                    text: modelData.name
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: Theme.large
                }
                Text {
                    width: parent.width
                    text: qsTr("Каналов: %1").arg(modelData.channels) + (modelData.note ? "  ·  " + modelData.note : "")
                    elide: Text.ElideRight
                    color: Theme.dim
                    font.pixelSize: Theme.small
                }
            }
            Text {
                id: action
                anchors.right: parent.right
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                text: parent.added ? qsTr("✓ Добавлен") : qsTr("Добавить")
                color: parent.added ? Theme.dim : Theme.accent
                font.pixelSize: Theme.normal
            }
            MouseArea {
                id: listMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.add(parent.modelData)
            }
        }
        Keys.onPressed: event => {
            if (Theme.isBack(event) || event.key === Qt.Key_Left || event.key === Qt.Key_Backspace)
                countryList.forceActiveFocus()
            else if (event.key === Qt.Key_Up && currentIndex <= 0)
                root.app.focusHeader()
            else if (Theme.isOk(event)) {
                if (!event.isAutoRepeat && currentIndex >= 0)
                    root.add(root.section.lists[currentIndex])
            } else
                return
            event.accepted = true
        }
    }
}
