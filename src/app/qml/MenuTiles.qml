// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of a menu that shows its choices side by side, each drawn (ADR-0488):
// where a panel goes, how high it is. The arrows go from one to another. In
// the menu bar it leaves its menu open, and may show as `cells`: names in two
// columns, any of them on (ADR-0502).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuAct {
    id: root

    /// What it chooses, over the tiles.
    property string title
    /// Each one's `name` and drawing: `part` fills that part of the window
    /// drawn, `icon` stands instead of it, `tab` is a panel's (Icons.tabs) and
    /// `swatches` are colours.
    property var tiles: []
    /// The items the tiles stand for, which say what each is and run it.
    property var rows: []
    /// In two columns of names instead of a line of drawings.
    property bool cells: false
    readonly property int count: Math.max(rows.length, tiles.length)
    readonly property int columns: cells ? 2 : Math.max(1, count)
    /// The one it is now, -1 for none of them.
    property int current: rows.findIndex(row => row.chosen)
    property int at: Math.max(0, current)
    readonly property real tileHeight: cells ? Theme.control : Theme.scaled(54)

    signal picked(int index)

    function name(index: int): string {
        return tiles[index]?.name ?? rows[index]?.text ?? "";
    }
    function chosenAt(index: int): bool {
        return rows[index]?.chosen ?? current === index;
    }
    function runs(index: int): bool {
        return enabled && (rows[index]?.enabled ?? true);
    }
    function pick(index: int) {
        at = index;
        if (!runs(index))
            return;
        if (!stays)
            menu?.dismiss();
        // One that does not stay closes the menu as it runs.
        const row = rows[index];
        if (row?.stays)
            row.turned();
        else
            row?.triggered();
        picked(index);
    }
    /// Goes `by` tiles on; false at the end, where the menu goes on.
    function go(by: int): bool {
        const next = at + by;
        if (next < 0 || next >= count)
            return false;
        at = next;
        return true;
    }

    draws: true
    stays: !!menu?.pictures
    text: title
    leftPadding: 10
    rightPadding: 10
    implicitWidth: leftPadding + rightPadding + (cells ? Theme.scaled(290) : count * Theme.scaled(72))
    implicitHeight: visible ? Theme.scaled(title.length > 0 ? 24 : 4) + Math.ceil(count / columns) * tileHeight + Theme.scaled(4) : 0
    // The row is one control: the arrows change what it says, and Enter chooses it.
    Accessible.name: count > 0 ? title + ": " + name(at) : title
    Accessible.checked: count > 0 && chosenAt(at)
    onHighlightedChanged: {
        if (!pointer.hovered)
            at = cells ? 0 : Math.max(0, current);
    }
    onTurned: pick(at)
    Keys.onLeftPressed: event => event.accepted = go(-1)
    Keys.onRightPressed: event => event.accepted = go(1)
    Keys.onUpPressed: event => event.accepted = cells && go(-2)
    Keys.onDownPressed: event => event.accepted = cells && go(2)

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
        HoverHandler { id: pointer }
        Grid {
            y: Theme.scaled(root.title.length > 0 ? 24 : 4)
            columns: root.columns

            Repeater {
                // Made as the menu opens, as its other rows are.
                model: root.menu?.rowsReady === false ? 0 : root.count

                delegate: AbstractButton {
                    id: tile

                    required property int index
                    readonly property var modelData: root.tiles[index] ?? ({})
                    readonly property color ink: checked ? Theme.accentInk : Theme.ink
                    readonly property var swatches: root.rows[index]?.swatches ?? modelData.swatches ?? null
                    readonly property bool drawn: !!modelData.icon || !!modelData.part || !root.cells

                    objectName: modelData.objectName ?? ""
                    width: root.availableWidth / root.columns
                    height: root.tileHeight
                    checked: root.chosenAt(index)
                    opacity: root.runs(index) ? 1.0 : 0.6
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    Accessible.ignored: true
                    onClicked: root.pick(index)
                    onHoveredChanged: {
                        if (hovered)
                            root.at = index;
                    }

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        anchors.fill: parent
                        anchors.margins: root.cells ? 1 : 2
                        radius: Theme.radiusSmall
                        color: tile.checked ? Theme.accentWash : tile.hovered || tile.pressed ? Theme.hover : "transparent"
                        border.width: root.visualFocus && root.at === tile.index ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    contentItem: Item {
                        // Only what this one shows is made.
                        Loader {
                            id: drawing

                            x: root.cells ? Theme.scaled(8) : (parent.width - width) / 2
                            y: root.cells ? (parent.height - height) / 2 : Theme.scaled(7)
                            sourceComponent: tile.modelData.tab ? tabDrawing : tile.swatches?.length ? colours
                                           : tile.drawn ? iconDrawing : null
                        }
                        Component {
                            id: iconDrawing

                            Icon {
                                implicitWidth: Theme.scaled(root.cells ? 16 : 22)
                                implicitHeight: implicitWidth
                                lineWidth: 1.7
                                path: tile.modelData.icon ?? Icons.window
                                color: tile.ink

                                Icon {
                                    anchors.fill: parent
                                    visible: path.length > 0
                                    solid: true
                                    path: tile.modelData.part ?? ""
                                    color: tile.ink
                                }
                            }
                        }
                        Component {
                            id: tabDrawing

                            TabIcon {
                                implicitWidth: Theme.scaled(16)
                                implicitHeight: implicitWidth
                                kind: tile.modelData.tab
                                color: tile.checked ? Theme.accentInk : Theme.inkSoft
                            }
                        }
                        Component {
                            id: colours

                            Row {
                                Repeater {
                                    model: tile.swatches.slice(0, 3)

                                    Rectangle {
                                        required property color modelData

                                        width: Theme.scaled(8)
                                        height: Theme.scaled(16)
                                        color: modelData
                                        border.color: Theme.line
                                    }
                                }
                            }
                        }
                        PlainLabel {
                            tells: false
                            x: !root.cells ? (parent.width - width) / 2
                               : drawing.sourceComponent ? drawing.x + drawing.width + Theme.scaled(6)
                               : Theme.scaled(10)
                            y: root.cells ? (parent.height - height) / 2 : Theme.scaled(32)
                            width: Math.min(implicitWidth, root.cells ? parent.width - x - 4 : parent.width)
                            elide: Text.ElideRight
                            text: root.name(tile.index)
                            font.pixelSize: root.cells ? Theme.fontBody : Theme.fontSmall
                            color: tile.ink
                        }
                    }
                }
            }
        }
    }
}
