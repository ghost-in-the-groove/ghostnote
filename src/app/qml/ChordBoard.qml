// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

// Frets in low-to-high order. The highest string is the top line, as in tab.
ColumnLayout {
    id: board

    required property var frets
    required property int limit
    property int first: 1
    signal edited(var values)

    spacing: 2

    RowLayout {
        TextButton {
            text: "‹"
            Accessible.name: qsTr("Lower frets")
            enabled: board.first > 1
            onClicked: board.first = Math.max(1, board.first - 5)
        }
        PlainLabel {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Frets %1–%2").arg(board.first).arg(Math.min(board.limit, board.first + 4))
            color: Theme.inkSoft
        }
        TextButton {
            text: "›"
            Accessible.name: qsTr("Higher frets")
            enabled: board.first + 4 <= board.limit
            onClicked: board.first += 5
        }
    }

    Repeater {
        model: board.frets.length
        delegate: RowLayout {
            id: line

            required property int index
            readonly property int offset: board.frets.length - 1 - index
            readonly property int value: board.frets[offset]
            spacing: 0

            Repeater {
                model: 7
                delegate: AbstractButton {
                    id: cell

                    required property int index
                    readonly property int fret: index < 2 ? index - 1 : board.first + index - 2
                    readonly property bool chosen: line.value === fret
                    Layout.fillWidth: true
                    Layout.preferredWidth: 32
                    implicitHeight: Math.min(30, 218 / board.frets.length)
                    enabled: fret <= board.limit
                    hoverEnabled: true
                    Accessible.name: qsTr("String %1, %2").arg(line.index + 1).arg(fret < 0 ? qsTr("muted") : fret)
                    Accessible.checked: chosen
                    onClicked: {
                        const next = board.frets.slice();
                        next[line.offset] = chosen ? -1 : fret;
                        board.edited(next);
                    }
                    background: Rectangle {
                        color: cell.visualFocus || cell.hovered ? Theme.accentWash : "transparent"
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width
                            height: 1
                            color: Theme.line
                            visible: cell.index >= 2
                        }
                        Rectangle {
                            width: cell.index === 2 ? 3 : 1
                            height: parent.height
                            color: Theme.line
                            visible: cell.index >= 2
                        }
                    }
                    contentItem: PlainLabel {
                        text: cell.fret < 0 ? "×" : cell.fret
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: cell.chosen ? Theme.accentText : Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                        background: Rectangle {
                            anchors.centerIn: parent
                            width: height
                            height: parent.height
                            radius: height / 2
                            color: cell.chosen ? Theme.accent : Theme.surface
                        }
                    }
                }
            }
        }
    }
}
