// SPDX-License-Identifier: AGPL-3.0-or-later
// A stretch of the rig where the sound runs along several paths at once
// (ADR-0441, section 3): one wider card, "2 paths", with each path's blocks as
// small cards that can be turned off and on, chosen and opened, and the blocks
// that divide and join the paths (a split, a mix) beside its name. Adding to a
// path, moving a block across paths and drawing cables are the board's, which
// the card has a door to.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: card

    objectName: "rigPathsCard"

    required property RigEditor editor
    /// The stretch as the strip's model gives it: `paths`, lists of the
    /// blocks of each path, and `routers`, the blocks that route the sound.
    required property var paths
    required property var routers
    property color tint: Theme.accent
    /// The player asks for the board of the rig.
    signal boardRequested()
    /// A full view is open: the stretch is one row of small cards.
    property bool viewing: false

    // The cards go by their number, so that a block turned off or on keeps its
    // card, and the keyboard; what a card shows as the stretch shrinks.
    readonly property var none: ({row: -1, effectId: 0, kind: "", name: "", bypassed: false})
    readonly property var all: viewing ? routers.concat(...paths) : []

    readonly property int miniGap: 6
    readonly property int headHeight: 30
    readonly property int rowHeight: viewing ? 34
                                             : Math.max(24, Math.min(34, (height - headHeight - 8)
                                                                      / Math.max(1, paths.length)
                                                                      - miniGap))

    implicitWidth: (viewing ? flat.width + title.width + 28 : Math.max(title.width
                                + routerRow.width + 24 + door.width + 8, columns.width + 16))
    radius: Theme.radiusCard
    color: Theme.surface
    border.width: 1
    border.color: Theme.line
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("%n paths", "", card.paths.length)

    PlainLabel {
        id: title

        x: 12
        y: card.viewing ? (card.height - height) / 2 : 6
        height: card.viewing ? undefined : card.headHeight - 8
        verticalAlignment: Text.AlignVCenter
        text: qsTr("%n paths", "", card.paths.length)
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
    }
    // The door to the board, where blocks are put on a path and cables drawn.
    TextButton {
        id: door

        objectName: "rigPathsDoor"
        visible: !card.viewing
        anchors.right: parent.right
        anchors.rightMargin: 6
        y: 3
        implicitHeight: 24
        text: qsTr("Edit rig")
        Accessible.name: qsTr("Edit the paths on the board of the rig")
        onClicked: card.boardRequested()
    }
    // The blocks that divide and join the paths.
    Row {
        id: routerRow

        visible: !card.viewing
        x: title.x + title.width + 10
        y: 4
        spacing: card.miniGap

        Repeater {
            model: card.routers.length

            delegate: RigMiniCard {
                required property int index

                editor: card.editor
                block: card.routers[index] ?? card.none
                tint: card.tint
                baseWidth: 150
                implicitHeight: card.headHeight - 6
            }
        }
    }
    Column {
        id: columns

        visible: !card.viewing
        x: 8
        y: card.headHeight
        spacing: card.miniGap

        Repeater {
            model: card.paths.length

            delegate: Row {
                id: path

                required property int index
                readonly property var blocks: card.paths[index] ?? []

                spacing: card.miniGap

                Repeater {
                    model: path.blocks.length

                    delegate: RigMiniCard {
                        required property int index

                        editor: card.editor
                        block: path.blocks[index] ?? card.none
                        tint: card.tint
                        implicitHeight: card.rowHeight
                    }
                }
                // A path that goes by with no block.
                PlainLabel {
                    visible: path.blocks.length === 0
                    height: card.rowHeight
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Straight through")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
            }
        }
    }
    // With a view open, every block of the stretch in one row.
    Row {
        id: flat

        visible: card.viewing
        x: title.x + title.width + 10
        anchors.verticalCenter: parent.verticalCenter
        spacing: card.miniGap

        Repeater {
            model: card.all.length

            delegate: RigMiniCard {
                required property int index

                editor: card.editor
                block: card.all[index] ?? card.none
                tint: card.tint
                baseWidth: 150
                showCost: false
            }
        }
    }
}
