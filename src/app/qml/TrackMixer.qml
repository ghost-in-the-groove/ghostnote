// SPDX-License-Identifier: AGPL-3.0-or-later
// Every channel of the song beside the chain of one (ADR-0484): the tracks,
// scrolled when they do not fit, and the returns and the master always in
// sight, under them or after them. A line parts the three: the master is no bus.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property var desk
    required property var laid
    readonly property int titleHeight: Theme.scaled(20)
    /// What keeps the master apart from the buses over it.
    readonly property int apart: Theme.scaled(4)
    readonly property int busesHeight: titleHeight + desk.buses.length * laid.row + apart

    function reveal() {
        const i = desk.tracks.indexOf(desk.channel);
        if (i >= 0)
            list.positionViewAtIndex(i, GridView.Contain);
    }
    objectName: "trackMixer"
    Accessible.role: Accessible.List
    Accessible.name: qsTr("Tracks")
    Connections {
        target: root.desk
        function onChannelChanged() { Qt.callLater(root.reveal); }
    }
    Component.onCompleted: Qt.callLater(reveal)

    GridView {
        id: list
        x: 4
        y: 4
        width: root.laid.one ? root.width - 4 : root.laid.trackColumns * cellWidth - 4
        height: root.laid.one ? Math.min(root.desk.tracks.length * cellHeight, root.height - y - 4 - root.busesHeight)
                              : root.laid.rows * cellHeight
        cellWidth: root.laid.cell + 4
        cellHeight: root.laid.row
        flow: root.laid.one ? GridView.FlowLeftToRight : GridView.FlowTopToBottom
        clip: true
        keyNavigationEnabled: false
        boundsBehavior: Flickable.StopAtBounds
        // Tab reaches the rows past the edge, which have to be made.
        cacheBuffer: 200
        model: root.desk.tracks
        ScrollBar.vertical: Scroll { visible: root.laid.one && root.laid.scrolls }
        ScrollBar.horizontal: Scroll { visible: !root.laid.one && root.laid.scrolls }
        delegate: TrackMixerRow {
            required property int modelData
            channel: modelData
            desk: root.desk
            laid: root.laid
            width: root.laid.cell
            height: root.laid.row
        }
    }
    Rectangle {
        x: root.laid.one ? 4 : list.x + list.width + 2
        y: root.laid.one ? title.y + 1 : 4
        width: root.laid.one ? root.width - x - 4 : 1
        height: root.laid.one ? 1 : root.laid.rows * root.laid.row
        color: Theme.line
    }
    PlainLabel {
        id: title
        visible: root.laid.one
        x: 14
        y: list.y + list.height
        height: root.titleHeight
        padding: 0
        topPadding: 2
        verticalAlignment: Text.AlignVCenter
        text: qsTr("Buses")
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }
    PlainLabel {
        visible: !root.laid.one
        x: list.x + list.width + 4 - width / 2 + 7
        y: (root.height - height) / 2
        width: Theme.scaled(60)
        height: 14
        rotation: -90
        padding: 0
        horizontalAlignment: Text.AlignHCenter
        text: qsTr("Buses")
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }
    Repeater {
        model: root.desk.buses
        TrackMixerRow {
            id: bus
            required property int modelData
            required property int index
            readonly property int line: root.laid.one ? index : index % root.laid.rows
            channel: modelData
            desk: root.desk
            laid: root.laid
            x: root.laid.one ? 4 : list.x + list.width + 20 + Math.floor(index / root.laid.rows) * (width + 4)
            y: (root.laid.one ? title.y + title.height : 4) + line * root.laid.row + (root.laid.one && channel === -3 ? root.apart : 0)
            width: root.laid.busCell
            height: root.laid.row
            Rectangle {
                visible: root.laid.one && bus.channel === -3
                y: -3
                width: root.width - 8
                height: 1
                color: Theme.line
            }
        }
    }
}
