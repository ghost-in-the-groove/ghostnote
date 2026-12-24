// SPDX-License-Identifier: AGPL-3.0-or-later
// A piece of paper with a sample of a score on it, engraved as the score would
// be, for the previews of Settings (ADR-0490). What is put in it is drawn over
// the sample, in staff spaces.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    required property PreviewLook look
    /// The highest the sample may be, and the room round it.
    property real most: 14 * Theme.fontBody
    property real margin: Theme.fontBody
    /// How much of the sample's width shows, from its start.
    property real shown: 1
    property alias score: engraved
    default property alias over: layer.data

    width: parent?.width ?? 0
    implicitHeight: engraved.height + 1.8 * margin
    radius: 4
    color: look.page.paper

    Elevation {
        radius: parent.radius
        blur: 10
        offset.y: 2
    }

    Item {
        id: clip

        anchors.centerIn: parent
        width: engraved.width * root.shown
        height: engraved.height
        clip: root.shown < 1

        ScoreSample {
            id: engraved

            width: Math.floor(Math.min((root.width - 2 * root.margin) / root.shown, root.most / Math.max(0.01, ratio)))
            height: Math.ceil(width * ratio)
            engraving: root.look.now("scoreStyle")
            stroke: root.look.now("staffStroke")
            drawings: root.look.values.windowSettings.symbolDrawings
            colours: root.look.values.windowSettings.symbolColours
            paper: root.look.page.paper
            ink: root.look.page.ink
            staff: root.look.page.staff
        }
        Item {
            id: layer

            readonly property real space: engraved.width / Math.max(1, engraved.area.width)

            transform: [
                Translate { x: -engraved.area.x; y: -engraved.area.y },
                Scale { xScale: layer.space; yScale: layer.space }
            ]
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.look.veil
    }
}
