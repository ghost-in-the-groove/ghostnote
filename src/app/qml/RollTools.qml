// SPDX-License-Identifier: AGPL-3.0-or-later
// How the notes of a fretted instrument are seen (ADR-0487): with its aids or
// as in any piano roll, and by keys or by strings. Nothing for an instrument
// without frets.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Row {
    id: root

    property RollState roll: null
    property NotesLaneView lane: null
    /// The icon of the caret's track, which says what it is.
    property string icon
    property bool words: true

    visible: lane?.fretted ?? false
    spacing: 5

    AbstractButton {
        id: guitar

        readonly property string name: {
            const names = { bass: qsTr("Bass"), ukulele: qsTr("Ukulele"), banjo: qsTr("Banjo"),
                            mandolin: qsTr("Mandolin"), lute: qsTr("Lute"), shamisen: qsTr("Shamisen") };
            const kind = Object.keys(names).find(each => root.icon.includes(each));
            return kind ? names[kind] : qsTr("Guitar");
        }

        objectName: "rollGuitar"
        implicitHeight: Theme.toolSmall
        implicitWidth: pickRow.implicitWidth + 16
        checked: root.roll?.guitar ?? true
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.CheckBox
        Accessible.checked: checked
        Accessible.name: qsTr("%1 view").arg(name)
        onClicked: root.roll?.show("guitar", !checked)

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: guitar.pressed ? Theme.pressed : guitar.checked ? Theme.accentWash
                                                                    : guitar.hovered ? Theme.hover : "transparent"
            border.width: guitar.visualFocus ? 2 : 1
            border.color: guitar.visualFocus ? Theme.accentInk
                        : guitar.checked ? Qt.alpha(Theme.accentInk, 0.5) : Theme.line
        }
        contentItem: Item {
            Row {
                id: pickRow

                anchors.centerIn: parent
                spacing: 5

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.scaled(16)
                    height: width
                    path: Icons.pick
                    color: guitar.checked ? Theme.accentInk : Theme.inkSoft
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.words
                    text: guitar.name
                    font.pixelSize: Theme.fontSmall
                    color: guitar.checked ? Theme.accentInk : Theme.inkSoft
                }
            }
        }
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: qsTr("%1 view: strings, frets, hand and technique. Without it, a plain piano roll").arg(name)
    }

    SegmentedControl {
        objectName: "rollRows"
        visible: guitar.checked
        implicitHeight: Theme.toolSmall
        sidePadding: root.words ? 8 : 4
        labels: [qsTr("Keys"), qsTr("Strings")]
        symbolsOnly: !root.words
        symbols: [Icons.keyboardKeys, Icons.strings]
        hints: [qsTr("A row for each pitch, beside the keyboard"), qsTr("A row for each string, with its frets")]
        currentIndex: root.roll?.strings ? 1 : 0
        onActivated: index => root.roll?.put("view", index === 1 ? "strings" : "keys", "keys")
    }
}
