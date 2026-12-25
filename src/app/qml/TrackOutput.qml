// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the chain comes out in the Track view (ADR-0484): the console's column
// of the channel, what it sends to the returns, its pan, and its fader with its
// scale and its level, in that order; with its loudness on the master, where
// there is height for it. Low or in a column, the same as bars.
import QtQuick
import Ghostnote.App

ConsoleChannel {
    id: root

    required property var laid
    readonly property bool low: laid.kind === "low"
    readonly property bool standing: laid.kind === "medium" || laid.kind === "high"
    /// The room its bars take, for one that stacks it.
    readonly property int least: bars.item?.height ?? 0

    objectName: "trackOutput"

    component Title: PlainLabel {
        width: parent.width
        height: Theme.scaled(20)
        padding: 0
        leftPadding: 2
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
    }

    Loader {
        active: root.standing
        anchors.fill: parent
        sourceComponent: Item {
            id: stand
            readonly property bool beside: root.laid.kind === "medium" && root.width >= Theme.scaled(130)
            Column {
                id: head
                width: parent.width
                spacing: 6
                Title { text: qsTr("Output") }
                Grid {
                    visible: root.track
                    columns: stand.beside ? 2 : 1
                    columnSpacing: 6
                    rowSpacing: 2
                    Repeater {
                        model: root.track ? ["reverb", "delay"] : []
                        ConsoleSend {
                            strip: root
                            numeral: true
                            width: stand.beside ? (head.width - 4) / 2 : head.width
                            height: Theme.scaled(26)
                        }
                    }
                }
                Loader {
                    active: root.track
                    visible: active
                    width: parent.width
                    height: Theme.scaled(35)
                    sourceComponent: ConsolePan { strip: root }
                }
            }
            ConsoleFader {
                strip: root
                x: (parent.width - width) / 2
                y: head.height + 4
                width: Math.min(parent.width, Theme.scaled(100))
                height: (loudness.visible ? loudness.y - 10 : parent.height) - y
            }
            Loader {
                id: loudness
                objectName: "effectMetersLoader"
                active: root.laid.kind === "high" && root.channel === -3 && root.desk.meters !== null
                visible: active && height >= 96
                y: Math.round(head.height + (parent.height - head.height) * 0.5)
                width: parent.width
                height: Math.max(0, parent.height - y)
                sourceComponent: MeterStrip {
                    objectName: "effectMeters"
                    hub: root.desk.meters
                    point: root.point
                    pointName: root.name
                    tint: root.hue
                }
            }
        }
    }
    Loader {
        id: bars
        active: !root.standing
        width: parent.width
        sourceComponent: Column {
            id: column
            readonly property int bar: Theme.scaled(root.low ? 25 : 28)
            spacing: 4
            Title {
                visible: !root.low
                text: qsTr("Output")
            }
            ConsoleFader {
                visible: !root.low || !root.track
                strip: root
                flat: true
                width: parent.width
                height: column.bar
            }
            Loader {
                active: root.track
                visible: active
                width: parent.width
                height: column.bar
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
                    numeral: true
                    width: column.width
                    height: column.bar
                }
            }
            // What comes into a return, where it has no column of its own.
            Title {
                visible: arriving.count > 0
                text: qsTr("What comes in")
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
                    height: column.bar
                }
            }
        }
    }
}
