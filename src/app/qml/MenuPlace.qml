// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a panel docks, or its own window (ADR-0421), on one row of a menu that
// stays open: Left and Right go over the four places and Enter takes it there.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuAct {
    id: root

    required property PanelLayout layout
    required property string panel
    readonly property PanelEntry entry: layout.panel(panel)
    readonly property var places: ["left", "right", "bottom", "window"]
    readonly property var titles: [PanelNames.placeTitle("left"), PanelNames.placeTitle("right"),
                                   PanelNames.placeTitle("bottom"), qsTr("In a window of its own")]
    readonly property var drawings: [Icons.panelLeft, Icons.panelRight, Icons.panelBottom, Icons.popOut]
    readonly property int current: entry.detached ? 3 : places.indexOf(entry.place)
    property int at: current

    function put(index: int) {
        at = index;
        if (index === current)
            return;
        if (index === 3) {
            layout.detach(panel);
            return;
        }
        const away = entry.detached;
        layout.moveTo(panel, places[index]);
        if (away)
            layout.dock(panel);
    }

    objectName: "place_" + panel
    draws: true
    scene: "place"
    text: PanelNames.title(panel)
    leftPadding: 10
    rightPadding: 6
    implicitWidth: Theme.scaled(300)
    Accessible.name: text + ": " + titles[at]
    onHighlightedChanged: {
        if (!pointer.hovered)
            at = current;
    }
    onTurned: put(at)
    // At its ends the menu goes on.
    Keys.onLeftPressed: event => {
        event.accepted = at > 0;
        at = Math.max(0, at - 1);
    }
    Keys.onRightPressed: event => {
        event.accepted = at < 3;
        at = Math.min(3, at + 1);
    }

    contentItem: Item {
        HoverHandler { id: pointer }
        TabIcon {
            id: icon

            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(16)
            height: width
            kind: PanelNames.kind(root.panel)
        }
        PlainLabel {
            x: icon.width + 8
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, parent.width - x - choices.width - 6)
            text: root.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
            color: root.ink
        }
        Row {
            id: choices

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter

            Repeater {
                model: root.menu?.rowsReady ? 4 : 0

                AbstractButton {
                    id: place

                    required property int index

                    objectName: root.panel + "_" + root.places[index]
                    width: Theme.scaled(28)
                    height: Theme.scaled(26)
                    checked: root.current === index
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    Accessible.ignored: true
                    onClicked: root.put(index)
                    onHoveredChanged: {
                        if (hovered)
                            root.at = index;
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    background: Rectangle {
                        radius: 5
                        color: place.checked ? Theme.accentWash : place.hovered ? Theme.hover : "transparent"
                        border.width: root.visualFocus && root.at === place.index ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    contentItem: Item {
                        Icon {
                            anchors.centerIn: parent
                            width: Theme.scaled(17)
                            height: width
                            path: root.drawings[place.index]
                            color: place.checked ? Theme.accentInk : Theme.inkSoft
                        }
                    }
                }
            }
        }
    }
}
