// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import Ghostnote.App

Item {
    id: root
    required property string skin
    required property string label
    property string artwork
    /// The name over the one painted on a head.
    property string plate
    readonly property bool head: ["chime", "edge", "roar", "bloom", "forge", "american", "british", "modern", "sunset"].includes(skin)
    readonly property bool box: skin === "cabinet"
    readonly property bool pedal: !head && !box && skin !== "jack"
    Accessible.ignored: true

    Image {
        id: shell
        anchors.fill: parent
        source: root.artwork ? "../rig/board-" + root.artwork + ".png" : "../rig/" + root.skin + (root.head ? "-mini.png" : ".png")
        fillMode: Image.PreserveAspectFit
        mipmap: true

        PlainLabel {
            visible: root.artwork === "cab"
            anchors.centerIn: parent
            text: root.label.match(/\d+×\d+/)?.[0] ?? "IR"
            color: "#ffe0a2"
            font.italic: true
            font.bold: true
            font.pixelSize: Math.max(10, shell.paintedWidth * 0.17)
        }
        Item {
            visible: !root.artwork
            anchors.centerIn: parent
            width: shell.paintedWidth
            height: shell.paintedHeight
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                y: parent.height * (root.box ? 0.73 : 0.1)
                spacing: parent.width * 0.04
                Repeater {
                    model: root.artwork ? 0 : root.pedal ? 3 : root.box ? 2 : 0
                    delegate: Image {
                        width: shell.paintedWidth * 0.22
                        height: width
                        source: "../rig/small-dial.png"
                        mipmap: true
                        Rectangle {
                            width: 1
                            height: parent.height * 0.32
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: parent.height * 0.14
                            color: "#fff4d3"
                        }
                    }
                }
            }
            PlainLabel {
                visible: root.pedal
                width: parent.width * 0.9
                anchors.centerIn: parent
                text: root.label.toUpperCase()
                color: "#0c1416"
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: Math.max(6, parent.width * 0.14)
                font.bold: true
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 5
                elide: Text.ElideRight
            }
            RigPlate {
                x: parent.width * 0.23
                y: parent.height * 0.1
                width: parent.width * 0.54
                height: parent.height * 0.37
                name: root.head ? root.plate : ""
            }
            Image {
                visible: root.pedal
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width * 0.24
                height: width
                y: parent.height * 0.7
                source: visible ? "../rig/foot.png" : ""
                mipmap: true
            }
        }
    }
}
