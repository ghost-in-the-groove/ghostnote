// SPDX-License-Identifier: AGPL-3.0-or-later
// The window in little, for the previews of Settings (ADR-0490): its bar, its
// panels, its desk with a page on it and what lies at the bottom, in the
// colours of a PreviewLook.
pragma ComponentBehavior: Bound
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    required property PreviewLook look
    property bool leftPanel: true
    property bool rightPanel: true
    property bool lowerPanel: false
    /// The lower panel under the side ones too.
    property bool lowerFull: false
    /// The page close, to see its paper.
    property bool near: false
    /// The panels come back to their places, over and over.
    property bool drifting: false
    /// The page has a caret where the reader left off.
    property bool caret: false
    /// What the desk has instead of the page.
    property Component main: null

    readonly property var c: look.colours
    readonly property real em: 0.8 * Theme.fontBody * Math.min(1, width / (26 * Theme.fontBody) + 0.15)

    width: parent?.width ?? 0
    implicitHeight: width / 1.62
    radius: 7
    color: c.desk
    border.color: c.line

    Elevation {
        radius: parent.radius
        blur: 16
        offset.y: 3
    }

    component Panel: Rectangle {
        id: panel

        property real shiftX: 0
        property real shiftY: 0

        color: root.c.bar
        border.color: root.c.line
        transform: Translate {
            x: panel.shiftX
            y: panel.shiftY
        }
    }

    component Drift: SequentialAnimation {
        id: drift

        required property Item item
        property real dx: 0
        property real dy: 0
        property real turn: 0

        running: root.drifting && !Theme.reduceMotion
        loops: Animation.Infinite

        PropertyAction { target: drift.item; property: "shiftX"; value: drift.dx }
        PropertyAction { target: drift.item; property: "shiftY"; value: drift.dy }
        PropertyAction { target: drift.item; property: "rotation"; value: drift.turn }
        PauseAnimation { duration: 600 }
        ParallelAnimation {
            NumberAnimation { target: drift.item; property: "shiftX"; to: 0; duration: 700; easing.type: Easing.InOutQuad }
            NumberAnimation { target: drift.item; property: "shiftY"; to: 0; duration: 700; easing.type: Easing.InOutQuad }
            NumberAnimation { target: drift.item; property: "rotation"; to: 0; duration: 700; easing.type: Easing.InOutQuad }
        }
        PauseAnimation { duration: 1900 }
    }

    Item {
        anchors.fill: parent
        anchors.margins: 1
        clip: true

        Item {
            id: desk

            x: root.leftPanel ? leftSide.width : 0
            y: roof.height
            width: parent.width - x - (root.rightPanel ? rightSide.width : 0)
            height: parent.height - y - (root.lowerPanel ? lower.height : 0)
            clip: true

            Loader {
                anchors.fill: parent
                sourceComponent: root.main ?? pages
            }
            Component {
                id: pages

                Item {
                    Rectangle {
                        id: sheet

                        readonly property real side: root.near ? 0.04 : 0.12

                        x: side * desk.width
                        y: 0.9 * root.em
                        width: desk.width - 2 * x
                        height: score.height
                        radius: 1
                        color: root.look.page.paper

                        ScoreSample {
                            id: score

                            width: Math.floor(parent.width)
                            height: Math.ceil(width * ratio)
                            sample: "page"
                            engraving: root.look.now("scoreStyle")
                            stroke: root.look.now("staffStroke")
                            paper: root.look.page.paper
                            ink: root.look.page.ink
                            staff: root.look.page.staff
                        }
                        Rectangle {
                            readonly property var system: score.systems[1] ?? Qt.rect(0, 0, 0, 0)
                            readonly property real space: score.width / Math.max(1, score.area.width)

                            visible: root.caret
                            x: (system.x + 0.45 * system.width - score.area.x) * space
                            y: (system.y - score.area.y) * space
                            width: 3 * space
                            height: system.height * space
                            radius: space
                            color: Qt.alpha(root.look.page.accent, 0.3)
                        }
                        Rectangle {
                            anchors.fill: parent
                            color: root.look.veil
                        }
                    }
                }
            }
        }

        Rectangle {
            id: roof

            width: parent.width
            height: 2.5 * root.em
            topLeftRadius: root.radius - 1
            topRightRadius: root.radius - 1
            color: root.c.bar

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: root.c.line
            }
            Row {
                x: 0.6 * root.em
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0.5 * root.em
                Repeater {
                    model: [Icons.open, Icons.undo]
                    Icon {
                        required property string modelData
                        width: 1.35 * root.em
                        height: width
                        path: modelData
                        color: root.c.inkSoft
                    }
                }
            }
            Rectangle {
                anchors.centerIn: parent
                width: 1.9 * root.em
                height: width
                radius: width / 2
                color: root.c.accent
                Icon {
                    anchors.centerIn: parent
                    width: 1.1 * root.em
                    height: width
                    path: Icons.play
                    filled: true
                    color: root.c.accentText
                }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 0.6 * root.em
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0.5 * root.em
                Repeater {
                    model: [Icons.metronome, Icons.gear]
                    Icon {
                        required property string modelData
                        width: 1.35 * root.em
                        height: width
                        path: modelData
                        color: root.c.inkSoft
                    }
                }
            }
        }

        Panel {
            id: leftSide

            visible: root.leftPanel
            bottomLeftRadius: root.lowerPanel && root.lowerFull ? 0 : root.radius - 1
            y: roof.height - 1
            width: 3.6 * root.em
            height: parent.height - y - (root.lowerPanel && root.lowerFull ? lower.height : 0) + 1

            Grid {
                x: 0.6 * root.em
                y: 0.7 * root.em
                columns: 2
                spacing: 0.45 * root.em
                Repeater {
                    model: 8
                    Rectangle {
                        width: 0.95 * root.em
                        height: width
                        radius: 3
                        opacity: 0.55
                        color: root.c.faint
                    }
                }
            }
        }
        Panel {
            id: rightSide

            visible: root.rightPanel
            bottomRightRadius: root.lowerPanel && root.lowerFull ? 0 : root.radius - 1
            x: parent.width - width
            y: leftSide.y
            width: 5.6 * root.em
            height: leftSide.height

            Column {
                x: 0.6 * root.em
                y: 0.7 * root.em
                spacing: 0.45 * root.em
                Repeater {
                    model: 3
                    Rectangle {
                        required property int index
                        width: (index === 0 ? 0.6 : 1) * (rightSide.width - 1.2 * root.em)
                        height: 0.95 * root.em
                        radius: 3
                        opacity: index === 0 ? 0.8 : 0.55
                        color: index === 0 ? root.c.accentInk : root.c.faint
                    }
                }
            }
        }
        Panel {
            id: lower

            readonly property bool full: root.lowerFull

            visible: root.lowerPanel
            bottomLeftRadius: full || !root.leftPanel ? root.radius - 1 : 0
            bottomRightRadius: full || !root.rightPanel ? root.radius - 1 : 0
            x: full || !root.leftPanel ? 0 : leftSide.width - 1
            y: parent.height - height
            width: parent.width - x - (full || !root.rightPanel ? 0 : rightSide.width - 1)
            height: 4.6 * root.em
            color: root.c.surface

            Behavior on x { NumberAnimation { duration: Theme.motion(250) } }
            Behavior on width { NumberAnimation { duration: Theme.motion(250) } }

            Repeater {
                model: [[0.04, 0.52, 0.65, "#7c9cf0"], [0.2, 0.74, 1.85, "#e8a04a"], [0.04, 0.9, 3.05, "#5fcb8d"]]
                Rectangle {
                    required property var modelData
                    x: modelData[0] * lower.width
                    y: modelData[2] * root.em
                    width: modelData[1] * lower.width
                    height: 0.75 * root.em
                    radius: 3
                    color: modelData[3]
                }
            }
        }
        Drift { item: leftSide; dx: 0.38 * leftSide.width; dy: 0.14 * leftSide.height; turn: 3 }
        Drift { item: rightSide; dx: -0.55 * rightSide.width; dy: 0.22 * rightSide.height; turn: -4 }
        Drift { item: lower; dx: 0.12 * lower.width; dy: -0.4 * lower.height }
    }
}
