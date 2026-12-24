// SPDX-License-Identifier: AGPL-3.0-or-later
// Every track of the console in little, in place of a scroll bar: which ones are
// out of sight, and a click or a drag that goes to them.
import QtQuick
import Ghostnote.App

Item {
    id: root
    required property var desk
    /// The list of tracks it scrolls.
    required property ListView view
    readonly property var tracks: desk.tracks
    readonly property int unit: tracks.reduce((sum, n) => sum + (desk.sideTracks.includes(n) && desk.sidesVisible ? 3 : 1), 0)
    readonly property real share: view.contentWidth > 0 ? width / view.contentWidth : 0

    objectName: "consoleMap"
    Accessible.ignored: true
    Row {
        anchors.verticalCenter: parent.verticalCenter
        Repeater {
            model: root.tracks
            Item {
                required property int modelData
                readonly property bool on: root.desk.channel === modelData
                width: root.width / Math.max(1, root.unit)
                       * (root.desk.sideTracks.includes(modelData) && root.desk.sidesVisible ? 3 : 1)
                height: 6
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 1
                    height: parent.on ? 6 : 4
                    radius: 1
                    color: root.desk.hue(parent.modelData)
                    opacity: parent.on ? 1 : 0.55
                }
            }
        }
    }
    Rectangle {
        x: (root.view.contentX - root.view.originX) * root.share
        width: root.view.width * root.share
        height: parent.height
        radius: 3
        color: Qt.alpha(Theme.ink, pointer.containsMouse || pointer.pressed ? 0.2 : 0.13)
        border.color: Qt.alpha(Theme.ink, 0.34)
    }
    MouseArea {
        id: pointer
        property real grip: 0
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        preventStealing: true
        function go(at: real) {
            const most = Math.max(0, root.view.contentWidth - root.view.width);
            root.view.contentX = root.view.originX + Math.max(0, Math.min(most, (at - grip) / root.share));
        }
        onPressed: mouse => {
            const left = (root.view.contentX - root.view.originX) * root.share;
            const wide = root.view.width * root.share;
            grip = mouse.x >= left && mouse.x <= left + wide ? mouse.x - left : wide / 2;
            go(mouse.x);
        }
        onPositionChanged: mouse => {
            if (pressed)
                go(mouse.x);
        }
    }
}
