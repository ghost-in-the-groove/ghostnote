// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

// Keep the letter optically centred on a peg. The accidental and octave
// share the column on its right, even for a pitch such as B-flat 2.
Item {
    id: root

    required property string name
    required property string octave
    required property real size
    property color ink: Theme.ink
    property bool peg: false

    implicitHeight: Math.ceil(size * 1.18)
    implicitWidth: letter.implicitWidth + suffix.width + size * 0.035

    Text {
        id: letter
        anchors.verticalCenter: parent.verticalCenter
        x: root.peg ? (root.width - width) / 2 : 0
        text: root.name.slice(0, 1)
        color: root.ink
        font.pixelSize: Math.max(1, root.size)
        font.weight: Font.DemiBold
    }
    Item {
        id: suffix
        anchors.left: letter.right
        anchors.leftMargin: root.size * 0.035
        anchors.verticalCenter: letter.verticalCenter
        height: root.size * 0.982
        width: Math.max(accidental.width, number.width)
        Text {
            id: accidental
            anchors.top: parent.top
            text: root.name.slice(1)
            font.pixelSize: Math.max(1, root.size * 0.52)
            color: root.ink
        }
        Text {
            id: number
            anchors.bottom: parent.bottom
            text: root.octave
            font.pixelSize: Math.max(1, root.size * (root.peg ? 0.53 : 0.45))
            font.weight: Font.Medium
            color: root.peg ? root.ink : Theme.inkSoft
        }
    }
}
