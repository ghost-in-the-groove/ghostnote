// SPDX-License-Identifier: AGPL-3.0-or-later
// What the colours of the notes on an instrument say: those that sound and those
// that come next (ADR-0497).
import QtQuick
import Ghostnote.App

Row {
    id: root

    required property color lit
    required property color next
    property bool showsNext: true

    spacing: Theme.scaled(14)

    component Entry: Row {
        id: entry

        required property string text
        property alias dot: dot

        spacing: Theme.scaled(6)

        Rectangle {
            id: dot

            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(9)
            height: width
            radius: width / 2
        }
        PlainLabel {
            tells: false
            text: entry.text
            color: Theme.inkSoft
            font.pixelSize: Theme.fontCaption
        }
    }

    Entry {
        text: qsTr("Current")
        dot.color: root.lit
    }
    Entry {
        visible: root.showsNext
        text: qsTr("Next")
        dot.color: "transparent"
        dot.border.color: root.next
        dot.border.width: 1.5
    }
}
