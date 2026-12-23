// SPDX-License-Identifier: AGPL-3.0-or-later
// Every channel of the song beside the chain of one (ADR-0484): the tracks,
// scrolled when they do not fit, and the returns and the master always in
// sight, under them or after them.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property var desk
    required property var laid
    readonly property int titleHeight: Theme.scaled(20)
    readonly property int busesHeight: titleHeight + desk.buses.length * laid.row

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
        x: 4
        y: root.laid.one ? list.y + list.height : 0
        width: root.laid.cell
        height: 1
        visible: root.laid.one
        color: Theme.line
    }
    PlainLabel {
        id: title
        visible: root.laid.one
        x: 14
        y: list.y + list.height
        height: root.titleHeight
        padding: 0
        verticalAlignment: Text.AlignVCenter
        text: qsTr("Buses")
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }
    PlainLabel {
        id: standing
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
    Grid {
        x: root.laid.one ? 4 : list.x + list.width + 20
        y: root.laid.one ? title.y + title.height : 4
        flow: Grid.TopToBottom
        rows: root.laid.one ? root.desk.buses.length : root.laid.rows
        columnSpacing: 4
        Repeater {
            model: root.desk.buses
            TrackMixerRow {
                required property int modelData
                channel: modelData
                desk: root.desk
                laid: root.laid
                width: root.laid.cell
                height: root.laid.row
            }
        }
    }
}
