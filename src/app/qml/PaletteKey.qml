// SPDX-License-Identifier: AGPL-3.0-or-later
// The key of a symbol, drawn as a small cap.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    property alias text: label.text

    visible: text.length > 0
    width: visible ? Math.max(height, label.implicitWidth + 6) : 0
    height: Theme.scaled(15)
    radius: 4
    color: Theme.bar
    border.width: 1
    border.color: Theme.line
    Accessible.ignored: true

    PlainLabel {
        id: label

        anchors.centerIn: parent
        font.pixelSize: Theme.scaled(10)
        font.weight: Font.DemiBold
        color: Theme.inkSoft
    }
}
