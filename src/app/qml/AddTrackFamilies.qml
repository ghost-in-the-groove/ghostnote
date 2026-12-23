// SPDX-License-Identifier: AGPL-3.0-or-later
// The families of the Add track window (ADR-0485), side by side: each with a
// drawing of its best known instrument. While something is searched for, those
// where nothing is found step back.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    /// `[{id, name, icon}]`, as InstrumentChoices tells them.
    required property var families
    property string current
    /// The families something was found in; null when nothing is searched for.
    property var found: null
    property int tileHeight: Theme.scaled(62)
    property int iconSize: Theme.scaled(26)
    property int letters: Theme.fontSmall

    signal chosen(string family)

    function step(from: int, by: int) {
        const to = from + by;
        if (to < 0 || to >= families.length)
            return;
        chosen(families[to].id);
        tiles.itemAt(to).forceActiveFocus(Qt.TabFocusReason);
    }

    implicitHeight: tileHeight + 4
    radius: Theme.radiusCard
    color: Theme.hover

    Row {
        anchors.fill: parent
        anchors.margins: 2

        Repeater {
            id: tiles

            model: root.families

            delegate: AbstractButton {
                id: tile

                required property var modelData
                required property int index
                readonly property bool selected: modelData.id === root.current
                readonly property color tint: selected ? Theme.accentInk : Theme.ink

                objectName: "addTrackFamily-" + modelData.id
                width: (root.width - 4) / root.families.length
                height: root.tileHeight
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                opacity: root.found === null || root.found.includes(modelData.id) ? 1.0 : 0.36
                Accessible.role: Accessible.PageTab
                Accessible.name: modelData.name
                Accessible.checked: selected
                onClicked: root.chosen(modelData.id)
                Keys.onLeftPressed: root.step(index, -1)
                Keys.onRightPressed: root.step(index, 1)

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: tile.selected ? Theme.accentWash : tile.hovered ? Theme.hover : "transparent"
                    border.width: tile.visualFocus ? 2 : tile.selected ? 1 : 0
                    border.color: tile.visualFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.4)
                }
                contentItem: Item {
                    Column {
                        anchors.centerIn: parent
                        spacing: Math.round(root.tileHeight * 0.07)

                        Icon {
                            readonly property bool drawn: tile.modelData.icon.length > 0

                            anchors.horizontalCenter: parent.horizontalCenter
                            width: root.iconSize
                            height: width
                            solid: drawn
                            path: drawn ? Icons.instrument(tile.modelData.icon)
                                        : tile.modelData.id === "midi" ? Icons.midi : Icons.star
                            color: tile.tint
                        }
                        PlainLabel {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: Math.min(implicitWidth, tile.width - 4)
                            text: tile.modelData.name
                            font.pixelSize: root.letters
                            font.weight: tile.selected ? Font.DemiBold : Font.Normal
                            color: tile.tint
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    }
}
