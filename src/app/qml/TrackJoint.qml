// SPDX-License-Identifier: AGPL-3.0-or-later
// Between two effects of the chain: a line the sound goes along, a place to
// drop one, and a button that adds one there.
import QtQuick
import Ghostnote.App

Item {
    id: root
    required property var desk
    required property int slot
    property bool side: false

    Rectangle {
        anchors.centerIn: parent
        visible: !target.containsDrag && !add.shown
        width: root.side ? parent.width : 3
        height: root.side ? 3 : parent.height
        radius: 1.5
        color: Theme.desk
        opacity: 0.75
    }
    Rectangle {
        anchors.centerIn: parent
        visible: target.containsDrag
        width: root.side ? parent.width : 2
        height: root.side ? 2 : parent.height
        color: Theme.accentInk
    }
    HoverHandler { id: over }
    ConsoleButton {
        id: add
        readonly property bool shown: (over.hovered || hovered || visualFocus) && enabled
        anchors.centerIn: parent
        z: 2
        width: Theme.scaled(20)
        height: width
        implicitHeight: height
        opacity: shown ? 1 : 0
        focusPolicy: Qt.NoFocus
        path: Icons.plus
        iconSize: 13
        rounding: width / 2
        enabled: root.desk.editor.ready && !root.desk.editor.full
        hint: qsTr("Add an effect here")
        background: Rectangle {
            radius: width / 2
            color: add.hovered ? Theme.accent : Theme.surface
            border.color: Theme.line
        }
        iconInk: hovered ? Theme.desk : Theme.ink
        Accessible.ignored: true
        onClicked: root.desk.addAt(root.desk.channel, add, root.slot)
    }
    DropArea {
        id: target
        anchors.fill: parent
        keys: ["consoleEffect"]
        onDropped: drop => root.desk.dropInsert(drop.source, root.desk.channel, root.slot)
    }
}
