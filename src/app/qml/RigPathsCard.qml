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
    property int laneWidth: 130
    property var portraits: ({})
    signal detailsRequested()

    // The cards go by their number, so that a block turned off or on keeps its
    // card, and the keyboard; what a card shows as the stretch shrinks.
    readonly property var none: ({row: -1, effectId: 0, kind: "", name: "", bypassed: false})

    readonly property int miniGap: 6
    readonly property int headHeight: 30
    readonly property int rowHeight: viewing ? 34
                                             : Math.max(24, Math.min(34, (height - headHeight - 8)
                                                                      / Math.max(1, paths.length)
                                                                      - miniGap))

    implicitWidth: (viewing ? branches.implicitWidth + 72 : Math.max(title.width
                                + routerRow.width + 24 + door.width + 8, columns.width + 16))
    radius: Theme.radiusCard
    color: viewing ? "#121619" : "#20252a"
    border.width: viewing ? 0 : 1
    border.color: RigIcons.edge
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("%n paths", "", card.paths.length)

    PlainLabel {
        id: title
        visible: !card.viewing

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
                showCost: !card.viewing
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
                        showCost: !card.viewing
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
    // With the inspector available, draw the parallel signal paths and
    // keep the split and mix selectable at the two junctions.
    Item {
        anchors.fill: parent
        visible: card.viewing
        clip: true

        Repeater {
            model: 2
            delegate: Rectangle {
                required property int index
                x: index === 0 ? 0 : card.width - width
                anchors.verticalCenter: parent.verticalCenter
                width: 11
                height: 2
                color: RigIcons.mint
            }
        }
        Rectangle {
            anchors.centerIn: parent
            width: parent.width - 18
            height: Math.max(0, branches.height - branches.laneHeight)
            color: "transparent"
            radius: Math.min(12, height / 2)
            border.width: 2
            border.color: RigIcons.mint
        }
        Column {
            id: branches
            readonly property int laneHeight: Math.max(30, Math.min(48, (card.height - 4) / Math.max(1, card.paths.length) - spacing))
            anchors.centerIn: parent
            spacing: 10

            Repeater {
                model: card.viewing ? card.paths.length : 0
                delegate: Item {
                    id: lane
                    required property int index
                    readonly property var blocks: card.paths[index] ?? []
                    height: branches.laneHeight
                    width: Math.max(card.laneWidth, blocks.width)
                    Rectangle {
                        anchors.centerIn: parent
                        width: card.width - 42
                        height: 2
                        color: RigIcons.mint
                    }
                    Row {
                        id: blocks
                        anchors.centerIn: parent
                        spacing: 22
                        Repeater {
                            model: lane.blocks.length
                            delegate: RigQuickCard {
                                required property int index
                                readonly property var shown: lane.blocks[index] ?? card.none
                                editor: card.editor
                                portraits: card.portraits
                                width: card.laneWidth
                                height: lane.height
                                block: shown.effectId
                                row: shown.row
                                name: shown.name
                                kind: shown.kind
                                bypassed: shown.bypassed
                                movable: false
                                onMenuRequested: card.boardRequested()
                                onDetailsRequested: card.detailsRequested()
                            }
                        }
                    }
                }
            }
        }
        Repeater {
            model: card.viewing ? card.routers.length : 0
            delegate: AbstractButton {
                id: junction
                required property int index
                readonly property var shown: card.routers[index] ?? card.none
                x: index % 2 ? card.width - width : 0
                y: (card.height - height) / 2 + (Math.floor(index / 2) - Math.floor((card.routers.length - 1) / 2) / 2) * 23
                width: 22
                height: 22
                hoverEnabled: true
                Accessible.name: shown.name
                ToolTip.visible: hovered || visualFocus
                ToolTip.text: shown.name
                background: Rectangle {
                    anchors.centerIn: parent
                    width: junction.hovered || junction.visualFocus ? 16 : 10
                    height: width
                    radius: width / 2
                    color: junction.shown.effectId === card.editor.openId ? RigIcons.amber : RigIcons.mint
                }
                onClicked: {
                    card.editor.current = shown.row;
                    card.editor.openId = shown.effectId;
                }
            }
        }
    }
}
