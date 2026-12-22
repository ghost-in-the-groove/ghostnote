// SPDX-License-Identifier: AGPL-3.0-or-later
// Open strings and frets both arrive in low-to-high order. ChordInput
// resolves the fingering, including compact shapes and multi-digit frets.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property string notes
    property string before
    property var frets: []
    readonly property bool diagram: frets.length > 0
    readonly property var previous: before.trim().split(/\s+/, 16)
    readonly property var strings: notes.trim() ? notes.trim().split(/\s+/, 16) : []
    readonly property int first: {
        const played = Array.from(frets).filter(fret => fret > 0);
        return !played.length || Math.max(...played) <= 4 ? 1 : Math.min(...played);
    }
    readonly property int rows: Math.max(4, Math.max(0, ...Array.from(frets)) - first + 1)
    readonly property real gap: width / Math.max(1, strings.length)

    implicitHeight: Theme.scaled(diagram ? 76 : 50)
    implicitWidth: Theme.scaled(216)
    clip: true
    Accessible.role: Accessible.StaticText
    Accessible.name: diagram ? Array.from(frets).map(fret => fret < 0 ? "×" : fret).join(" ") : notes

    PlainLabel {
        visible: root.diagram && root.first > 1
        text: root.first
        color: Theme.inkSoft
        font.pixelSize: Theme.fontCaption
        y: Theme.scaled(19)
    }

    Repeater {
        model: root.diagram ? root.rows + 1 : 0
        Rectangle {
            required property int index

            x: root.gap / 2
            y: Theme.scaled(19) + index * (root.height - Theme.scaled(19)) / root.rows - height
            width: root.width - root.gap
            height: index === 0 && root.first === 1 ? 2 : 1
            color: Theme.line
        }
    }

    Repeater {
        model: root.strings
        Item {
            id: course

            required property string modelData
            required property int index
            readonly property int fret: root.frets[index] ?? -1
            readonly property bool changed: modelData !== root.previous[index]

            width: root.gap
            x: index * width
            height: root.height

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.diagram ? Theme.scaled(19) : 0
                height: parent.height - y
                width: course.index < root.strings.length / 2 ? 2 : 1
                color: Theme.faint
            }
            PlainLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.diagram ? 0 : (parent.height - height) / 2
                width: Math.max(0, Math.min(parent.width - 1, Theme.scaled(root.diagram ? 20 : 40)))
                height: Theme.scaled(root.diagram ? 17 : 26)
                text: !root.diagram ? course.modelData : course.fret < 0 ? "×" : course.fret ? "" : "○"
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                fontSizeMode: Text.Fit
                minimumPixelSize: 8
                elide: Text.ElideRight
                color: course.changed ? Theme.accentInk : Theme.inkSoft
                background: Rectangle {
                    visible: !root.diagram
                    color: course.changed ? Theme.accentWash : Theme.surface
                    border.color: course.changed ? Theme.accent : Theme.line
                    radius: Theme.radiusSmall
                }
            }
            Rectangle {
                visible: root.diagram && course.fret > 0
                anchors.horizontalCenter: parent.horizontalCenter
                y: Theme.scaled(19) + (course.fret - root.first + 0.5)
                   * (parent.height - Theme.scaled(19)) / root.rows - height / 2
                width: Theme.scaled(14)
                height: width
                radius: width / 2
                color: Theme.accent
            }
        }
    }
}
