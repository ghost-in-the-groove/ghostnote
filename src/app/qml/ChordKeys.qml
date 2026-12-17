// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

// Two octaves, with the raised keys at the boundaries of adjacent naturals.
Item {
    id: keyboard

    required property var notes
    property int base: 48
    signal picked(int midi)
    implicitHeight: 128

    Repeater {
        model: 24
        delegate: AbstractButton {
            id: key

            required property int index
            readonly property int midi: keyboard.base + index
            readonly property bool sharp: [1, 3, 6, 8, 10].includes(index % 12)
            readonly property real unit: keyboard.width / 14
            readonly property bool chosen: keyboard.notes.includes(midi)
            text: ["C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"][index % 12]
            Accessible.name: text + (Math.floor(midi / 12) - 1)
            Accessible.checked: chosen
            x: unit * (Math.floor(index / 12) * 7 + [0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6][index % 12]) - (sharp ? width / 2 : 0)
            z: sharp ? 1 : 0
            width: unit * (sharp ? 0.65 : 1)
            height: keyboard.height * (sharp ? 0.6 : 1)
            onClicked: keyboard.picked(midi)
            background: Rectangle {
                radius: 3
                color: key.chosen ? Theme.accent : key.sharp ? Theme.night : Theme.pearl
                border.color: key.visualFocus ? Theme.accentInk : Theme.line
                border.width: key.visualFocus ? 2 : 1
            }
            contentItem: PlainLabel {
                text: key.sharp ? "" : key.text
                color: key.chosen ? Theme.accentText : Theme.night
                verticalAlignment: Text.AlignBottom
                horizontalAlignment: Text.AlignHCenter
                bottomPadding: 8
                font.pixelSize: Theme.fontCaption
            }
        }
    }
}
