// SPDX-License-Identifier: AGPL-3.0-or-later
// What an effect of the chosen channel is taken by: a click is a click, and a
// drag carries it to another place of its chain, or a copy of it with Ctrl
// held. A place that takes it calls the console's dropInsert().
import QtQuick
import Ghostnote.App

MouseArea {
    id: root
    required property var desk
    required property int effectId
    required property string name
    property color tint: Theme.accent
    readonly property bool dragging: drag.active

    preventStealing: true
    cursorShape: drag.active ? Qt.ClosedHandCursor : Qt.PointingHandCursor
    drag.target: ghost
    drag.smoothed: false
    onPressed: mouse => {
        ghost.x = mouse.x;
        ghost.y = mouse.y;
        ghost.copying = (mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
    }
    onReleased: {
        if (ghost.Drag.active)
            ghost.Drag.drop();
    }
    Item {
        id: ghost
        property bool copying: false
        readonly property int origin: root.desk.channel
        readonly property int identity: root.effectId
        Drag.active: root.drag.active
        Drag.keys: ["consoleEffect"]
        Drag.source: ghost
        Rectangle {
            parent: root.desk
            visible: ghost.Drag.active
            z: 10
            readonly property point pos: visible ? root.mapToItem(root.desk, ghost.x, ghost.y) : Qt.point(0, 0)
            x: pos.x + 8
            y: pos.y + 5
            width: named.implicitWidth + 16
            height: Theme.scaled(24)
            radius: Theme.radiusSmall
            color: Theme.surface
            border.color: root.tint
            PlainLabel {
                id: named
                anchors.centerIn: parent
                text: (ghost.copying ? "+ " : "") + root.name
                color: Theme.ink
                font.pixelSize: Theme.fontCaption
            }
        }
    }
}
