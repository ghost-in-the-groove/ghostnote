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
            model: card.routers

            delegate: RigMiniCard {
                required property var modelData

                editor: card.editor
                block: modelData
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
            model: card.paths

            delegate: Row {
                id: path

                required property var modelData

                spacing: card.miniGap

                Repeater {
                    model: path.modelData

                    delegate: RigMiniCard {
                        required property var modelData

                        editor: card.editor
                        block: modelData
                        tint: card.tint
                        implicitHeight: card.rowHeight
                    }
                }
                // A path that goes by with no block.
                PlainLabel {
                    visible: path.modelData.length === 0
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
            model: card.viewing ? card.routers.concat(...card.paths) : []

            delegate: RigMiniCard {
                required property var modelData

                editor: card.editor
                block: modelData
                tint: card.tint
                baseWidth: 150
                showCost: false
            }
        }
    }
}
