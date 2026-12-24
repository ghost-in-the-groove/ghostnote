// SPDX-License-Identifier: AGPL-3.0-or-later
// The song string of a short song, drawn as its options in Settings say
// (ADR-0490): a wave, the dynamics, the sections or the measures of it.
pragma ComponentBehavior: Bound
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    property int mode: 0
    /// 0 no names, 1 names, 2 numbers and names.
    property int labels: 1
    property bool compact: true
    property bool played: true
    /// In a frame with the sections' names over it, or the drawing alone.
    property bool framed: true

    readonly property real em: Theme.fontSmall
    readonly property real position: 0.41
    readonly property var sections: [[qsTr("Riff"), 0, 4], [qsTr("Solo"), 4, 8], [qsTr("Ending"), 8, 12]]
    // Each bar: where it starts, how wide and how high it is, of 1.
    readonly property var parts: {
        switch (mode) {
        case 1:
            return [0.45, 0.45, 0.5, 0.6, 0.8, 0.85, 0.9, 1, 0.6, 0.6, 0.75, 0.3].map((high, i) => [i / 12, 1 / 12, high]);
        case 2:
            return sections.map(section => [section[1] / 12 + 0.003, (section[2] - section[1]) / 12 - 0.006, 1]);
        case 3:
            return Array.from({ length: 12 }, (_, i) => [i / 12 + 0.003, 1 / 12 - 0.006, 0.7]);
        }
        return Array.from({ length: 96 }, (_, i) => [i / 96, 0.0062, 0.25 + 0.7 * Math.abs(Math.sin(i * 0.7) * Math.cos(i * 0.23 + 1))
                                                                      * (i > 32 && i < 64 ? 1 : 0.75)]);
    }

    implicitHeight: framed ? drawing.y + drawing.height + 0.5 * em : 2.6 * Theme.fontBody
    radius: Theme.radiusCard
    color: framed ? Theme.bar : "transparent"
    border.width: framed ? 1 : 0
    border.color: Theme.line

    Item {
        id: drawing

        x: 0.6 * root.em
        y: root.framed ? 1.8 * root.em : 0.35 * root.em
        width: parent.width - 2 * x
        height: (root.compact ? 1.9 : 4.6) * root.em

        Behavior on height { NumberAnimation { duration: Theme.calm } }

        Repeater {
            model: root.framed && root.labels > 0 ? root.sections : []

            PlainLabel {
                required property int index
                required property var modelData

                x: modelData[1] / 12 * drawing.width
                y: -1.5 * root.em
                text: (root.labels === 2 ? (index + 1) + " " : "") + modelData[0]
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
        }
        Repeater {
            model: root.parts

            Rectangle {
                required property var modelData

                x: modelData[0] * drawing.width
                y: root.mode === 1 ? drawing.height - height : (drawing.height - height) / 2
                width: Math.max(1.5, modelData[1] * drawing.width)
                height: modelData[2] * drawing.height
                radius: root.mode > 1 ? 4 : root.mode === 1 ? 0 : 1
                opacity: root.mode === 0 ? 1 : 0.78
                color: root.played && modelData[0] < root.position ? Theme.accentInk : Theme.faint
            }
        }
        Rectangle {
            x: root.position * drawing.width
            y: -0.2 * root.em
            width: 2
            height: drawing.height + 0.4 * root.em
            color: Theme.ink
        }
    }
}
