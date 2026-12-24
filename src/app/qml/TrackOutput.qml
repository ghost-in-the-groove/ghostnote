// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the chain comes out in the Track view (ADR-0484): the channel's volume
// with its level in it, its pan and what it sends to the returns, and its
// meters where there is height for them.
import QtQuick
import Ghostnote.App

ConsoleChannel {
    id: root

    required property var laid
    readonly property bool low: laid.kind === "low"
    readonly property int bar: Theme.scaled(low ? 25 : 28)
    readonly property bool roomy: width >= Theme.scaled(136)
    /// The room its bars take, for one that stacks it.
    readonly property int least: column.height

    objectName: "trackOutput"
    Column {
        id: column
        width: parent.width
        spacing: 4
        PlainLabel {
            visible: !root.low
            width: parent.width
            height: Theme.scaled(20)
            padding: 0
            leftPadding: 2
            verticalAlignment: Text.AlignVCenter
            text: qsTr("Output")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        ConsoleFader {
            visible: !root.low || !root.track
            strip: root
            flat: true
            width: parent.width
            height: root.bar
        }
        Loader {
            active: root.track
            visible: active
            width: parent.width
            height: root.bar
            sourceComponent: ConsolePanBar {
                strip: root
                label: qsTr("Pan")
            }
        }
        Repeater {
            model: root.track ? ["reverb", "delay"] : []
            ConsoleSend {
                strip: root
                filled: true
                inset: 8
                numeral: !root.roomy
                width: column.width
                height: root.bar
            }
        }
        // What comes into a return, where it has no column of its own.
        PlainLabel {
            visible: arriving.count > 0
            width: parent.width
            height: Theme.scaled(20)
            padding: 0
            leftPadding: 2
            verticalAlignment: Text.AlignVCenter
            text: qsTr("What comes in")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        Repeater {
            id: arriving
            model: root.laid.kind === "side" && (root.channel === -1 || root.channel === -2) ? root.desk.count : 0
            ConsoleInput {
                required property int index
                desk: root.desk
                track: index
                field: root.channel === -1 ? "reverb" : "delay"
                filled: true
                inset: 8
                width: column.width
                height: root.bar
            }
        }
    }
    Loader {
        objectName: "effectMetersLoader"
        active: root.laid.kind === "high" && root.desk.meters !== null
        y: column.height + 10
        width: parent.width
        height: Math.max(0, parent.height - y)
        visible: height >= 96
        sourceComponent: MeterStrip {
            objectName: "effectMeters"
            hub: root.desk.meters
            point: root.point
            pointName: root.name
            tint: root.hue
        }
    }
}
