// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of a menu that shows its choices side by side, each drawn (ADR-0488):
// where a panel goes, how high it is. Left and Right go from one to another.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenuItem {
    id: root

    /// What it chooses, over the tiles.
    property string title
    /// Each one's `name` and drawing: `part` fills that part of the window
    /// drawn, and `icon` stands instead of it.
    property var tiles: []
    /// The one it is now, -1 for none of them.
    property int current: -1
    property int at: Math.max(0, current)

    signal picked(int index)

    function pick(index: int) {
        menu?.dismiss();
        picked(index);
    }

    text: title
    leftPadding: 10
    rightPadding: 10
    implicitWidth: leftPadding + rightPadding + tiles.length * Theme.scaled(72)
    implicitHeight: shown ? Theme.scaled(82) : 0
    // The row is one control: the arrows change what it says, and Enter chooses it.
    Accessible.name: tiles.length > 0 ? title + ": " + tiles[at].name : title
    onHighlightedChanged: at = Math.max(0, current)
    onTriggered: picked(at)
    Keys.onLeftPressed: at = Math.max(0, at - 1)
    Keys.onRightPressed: at = Math.min(tiles.length - 1, at + 1)

    background: null
    contentItem: Item {
        PlainLabel {
            tells: false
            y: Theme.scaled(4)
            text: root.title
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
            color: Theme.inkSoft
        }
        Row {
            y: Theme.scaled(24)

            Repeater {
                model: root.tiles

                delegate: AbstractButton {
                    id: tile

                    required property var modelData
                    required property int index
                    readonly property color ink: checked ? Theme.accentInk : Theme.ink

                    objectName: modelData.objectName ?? ""
                    width: root.availableWidth / root.tiles.length
                    height: Theme.scaled(54)
                    checked: root.current === index
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    Accessible.ignored: true
                    onClicked: root.pick(index)

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        anchors.fill: parent
                        anchors.margins: 2
                        radius: Theme.radiusSmall
                        color: tile.checked ? Theme.accentWash : tile.hovered || tile.pressed ? Theme.hover : "transparent"
                        border.width: root.visualFocus && root.at === tile.index ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    contentItem: Item {
                        Icon {
                            id: drawing

                            anchors.horizontalCenter: parent.horizontalCenter
                            y: Theme.scaled(7)
                            width: Theme.scaled(22)
                            height: width
                            lineWidth: 1.7
                            path: tile.modelData.icon ?? Icons.window
                            color: tile.ink
                        }
                        Icon {
                            anchors.fill: drawing
                            visible: path.length > 0
                            solid: true
                            path: tile.modelData.part ?? ""
                            color: tile.ink
                        }
                        PlainLabel {
                            tells: false
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: Theme.scaled(32)
                            text: tile.modelData.name
                            font.pixelSize: Theme.fontSmall
                            color: tile.ink
                        }
                    }
                }
            }
        }
    }
}
