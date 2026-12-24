// SPDX-License-Identifier: AGPL-3.0-or-later
// What each track sends to a return, to turn from the return itself: the tracks
// that send to it first when there are many.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root
    required property var desk
    property int channel: -1
    readonly property string field: channel === -1 ? "reverb" : "delay"
    property var tracks: []
    function openFor(bus: int, from: Item) {
        channel = bus;
        const sends = desk.backend.sendsTo(bus);
        const all = sends.map((v, i) => i);
        tracks = all.length > 8 ? all.filter(i => sends[i] > 0).concat(all.filter(i => !(sends[i] > 0))) : all;
        parent = from;
        x = (from.width - width) / 2;
        y = -height - 6;
        open();
    }

    objectName: "consoleInputs"
    width: Theme.scaled(260)
    height: Math.min(implicitHeight, Theme.scaled(420), (desk.Window.height || 600) - 16)
    margins: 8
    padding: 10
    focus: true
    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line
        Elevation { radius: parent.radius }
    }
    contentItem: ListView {
        id: list
        implicitHeight: contentHeight
        clip: true
        spacing: 4
        boundsBehavior: Flickable.StopAtBounds
        model: root.opened || root.visible ? root.tracks : []
        ScrollBar.vertical: Scroll {}
        header: PlainLabel {
            width: list.width
            height: Theme.scaled(26)
            verticalAlignment: Text.AlignTop
            text: qsTr("Into %1").arg(root.desk.nameOf(root.channel))
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        delegate: ConsoleInput {
            required property int modelData
            desk: root.desk
            track: modelData
            field: root.field
            width: list.width - 8
            height: Theme.scaled(28)
        }
    }
}
