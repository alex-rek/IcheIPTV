// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Channel logo, or the first letters of the name when there is none.
Rectangle {
    id: root
    property string source
    property string name
    radius: 6
    color: Theme.raised
    clip: true

    Text {
        anchors.centerIn: parent
        visible: image.status !== Image.Ready
        text: root.name.replace(/[^\p{L}\p{N}]/gu, "").substring(0, 2).toUpperCase()
        color: Theme.dim
        font.pixelSize: root.height * 0.38
        font.bold: true
    }
    Image {
        id: image
        anchors.fill: parent
        anchors.margins: 3
        source: root.source
        sourceSize: Qt.size(160, 160)
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        mipmap: true
    }
}
