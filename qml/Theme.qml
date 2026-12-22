// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick

QtObject {
    readonly property color background: "#12151b"
    readonly property color panel: "#1a1f28"
    readonly property color raised: "#252c38"
    readonly property color line: "#333c4b"
    readonly property color accent: "#2f8fd8"
    readonly property color focus: "#ffffff"
    readonly property color text: "#f0f3f7"
    readonly property color dim: "#9aa6b6"
    readonly property color star: "#ffc83d"
    readonly property color danger: "#ff7a70"

    readonly property int small: 14
    readonly property int normal: 16
    readonly property int large: 20
    readonly property int title: 26

    function time(ms) { return Qt.formatTime(new Date(ms), "HH:mm") }
    // The interface is in Russian whatever the system language is.
    function date(ms, format) { return new Date(ms).toLocaleDateString(Qt.locale("ru_RU"), format) }

    function isOk(event) {
        return event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Select
    }

    function isBack(event) {
        return event.key === Qt.Key_Escape || event.key === Qt.Key_Back || event.key === Qt.Key_Cancel || event.key === Qt.Key_Exit
    }

    // Letter shortcuts have to work in the Russian keyboard layout too: same physical keys.
    function letter(event) {
        const map = { "а": "f", "в": "d", "ь": "m" }
        const t = event.text.toLowerCase()
        return map[t] || t
    }
}
