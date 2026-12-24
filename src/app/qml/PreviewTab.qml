// SPDX-License-Identifier: AGPL-3.0-or-later
// A line of tablature with a few frets on it, for the previews of Settings that
// tell what a key does (ADR-0490): not a score, only strings, numbers, barlines
// and a caret, placed in staff spaces.
pragma ComponentBehavior: Bound
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    required property PreviewLook look
    /// [x, string from 1, what is written, whether it is the new one].
    property var notes: []
    /// How long the line is, its inner barlines, whether one ends it, and the
    /// caret's x and string, or none.
    property real length: 26
    property list<real> bars
    property bool ended: true
    property var caret: null
    property real most: 9 * Theme.fontBody
    /// The marks over it (ADR-0491): from where to where goes the measure one is
    /// in and what is selected, or null, and which note sounds, or -1.
    property var measure: null
    property var marked: null
    property int sounding: -1
    /// What is chosen for them.
    property string chosen: look.values.windowSettings.scoreMarks
    readonly property string caretLook: look.now("caretLook")
    readonly property bool dimmed: measure !== null && caretLook === "dim"
    readonly property var marks: ScoreMarks.looks(chosen, look.look.pageDark, look.page, !dimmed)
    default property alias over: strings.data

    /// A staff space, in pixels.
    readonly property real space: Math.min((width - 2 * Theme.fontBody) / length, most / 10.7)

    function stringY(string: real): real {
        return (string - 1) * 1.5 * space;
    }

    width: parent?.width ?? 0
    implicitHeight: 10.7 * space + 0.8 * Theme.fontBody
    radius: 4
    color: look.page.paper

    Elevation {
        radius: parent.radius
        blur: 10
        offset.y: 2
    }

    Item {
        id: strings

        x: (root.width - width) / 2
        y: 1.6 * root.space + 0.4 * Theme.fontBody
        width: root.length * root.space
        height: 7.5 * root.space

        Repeater {
            model: 6

            Rectangle {
                required property int index

                y: root.stringY(index + 1) - height / 2
                width: strings.width
                height: Math.max(1, 0.12 * root.space)
                color: root.look.page.staff
            }
        }
        Repeater {
            model: [0, ...root.bars, ...(root.ended ? [root.length] : [])]

            Rectangle {
                required property real modelData

                x: modelData * root.space - width / 2
                width: Math.max(1, 0.16 * root.space)
                height: strings.height
                color: root.look.page.ink
            }
        }
        Rectangle {
            x: ((root.caret?.[0] ?? 0) - 1.1) * root.space
            y: root.stringY(root.caret?.[1] ?? 1) - height / 2
            width: 2.2 * root.space
            height: 1.7 * root.space
            radius: 0.35 * root.space
            color: "transparent"
            border.color: root.marks.caret.edge
            border.width: root.dimmed ? 1.5 : 1
            visible: root.caret !== null && root.caretLook !== "filled"
            z: 1
        }
        Repeater {
            model: root.notes

            // The number stands on the paper, which breaks the string under it.
            Rectangle {
                required property var modelData

                x: modelData[0] * root.space - width / 2
                y: root.stringY(modelData[1]) - height / 2
                width: fret.implicitWidth + 0.3 * root.space
                height: 1.3 * root.space
                color: root.look.page.paper

                Text {
                    id: fret

                    anchors.centerIn: parent
                    text: parent.modelData[2]
                    textFormat: Text.PlainText
                    font.pixelSize: Math.max(6, 2 * root.space)
                    font.weight: parent.modelData[3] ? Font.Bold : Font.Normal
                    color: parent.modelData[3] ? root.look.page.accentInk : root.look.page.ink
                }
            }
        }

        // Over the music, as on the score.
        component Wash: Rectangle {
            property var span: null

            visible: span !== null
            x: (span?.[0] ?? 0) * root.space
            y: -0.9 * root.space
            width: ((span?.[1] ?? 0) - (span?.[0] ?? 0)) * root.space
            height: 9.3 * root.space
        }
        component Solid: Rectangle {
            property var note: null

            x: (note?.[0] ?? 0) * root.space - width / 2
            y: root.stringY(note?.[1] ?? 1) - height / 2
            z: 1
            visible: note !== null
            width: 2 * root.space
            height: 1.7 * root.space
            radius: 0.45 * root.space
            property color ink

            Text {
                anchors.centerIn: parent
                text: parent.note?.[2] ?? ""
                textFormat: Text.PlainText
                font.pixelSize: Math.max(6, 2 * root.space)
                color: parent.ink
            }
        }
        Wash {
            span: root.dimmed ? null : root.measure
            color: root.marks.measure.wash
        }
        Wash {
            span: root.dimmed ? [root.measure[1] + 0.1, root.length + 0.1] : null
            color: Qt.alpha(root.look.page.paper, root.marked ? 0 : 0.58)
        }
        Wash {
            id: chosenBeats

            span: root.marked
            radius: 0.3 * root.space
            color: root.marks.selection.wash
            border.color: Qt.alpha(root.marks.selection.edge, 0.55)

            Repeater {
                model: 2

                Rectangle {
                    required property int index

                    x: index * chosenBeats.width - width / 2
                    width: Math.max(2, 0.28 * root.space)
                    height: chosenBeats.height
                    radius: width / 2
                    color: root.marks.selection.edge
                }
            }
        }
        Wash {
            span: root.caret ? [root.caret[0] - 1.1, root.caret[0] + 1.1] : null
            radius: 0.4 * root.space
            color: root.marks.caret.wash
        }
        Wash {
            readonly property real at: root.notes[root.sounding]?.[0] ?? 0

            span: root.sounding >= 0 ? [at - 0.9, at + 0.9] : null
            color: root.marks.playback.wash
        }
        Solid {
            note: root.sounding >= 0 ? root.notes[root.sounding] : null
            color: root.marks.playback.colour
            ink: root.marks.playback.text
        }
        Solid {
            note: root.caret && root.caretLook === "filled"
                  ? root.notes.find(one => one[0] === root.caret[0] && one[1] === root.caret[1]) ?? [...root.caret, ""]
                  : null
            color: root.marks.caret.colour
            ink: root.marks.caret.text
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.look.veil
    }
}
