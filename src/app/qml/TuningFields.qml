// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's strings and capo (ADR-0046, ADR-0495): each string turned a semitone
// at a time, and the capo's fret. A change is made at once; when it moves notes,
// or cannot be made, it asks whether the notes or the frets stay, and the answer
// makes the same change the other way.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property ScoreDocument document
    required property int track
    /// The track as ScoreDocument.tracks gives it.
    required property var info
    /// A change keeps the tablature's frets instead of the sound.
    property bool keepFrets: false
    /// The change refused last, a function of keepFrets; null for none.
    property var refused: null

    readonly property string notes: info.tuning ?? ""
    readonly property var strings: notes.split(" ")
    readonly property int capo: info.capo ?? 0
    readonly property bool asks: refused !== null
                                 || (document.retuned.track === track && document.retuned.moved > 0)

    function make(change: var) {
        refused = change(keepFrets) ? null : change;
    }
    function apply(tuning: string, capo: int) {
        make(frets => document.retune(track, tuning, capo, frets));
    }
    function keep(frets: bool) {
        keepFrets = frets;
        if (refused !== null)
            make(refused);
        else if (!document.retune(track, notes, capo, frets))
            keepFrets = !frets;
    }

    onTrackChanged: refused = null
    onDocumentChanged: refused = null
    onNotesChanged: refused = null

    spacing: 8

    component Turn: AbstractButton {
        id: turn

        property string path

        Layout.fillWidth: true
        implicitHeight: Theme.scaled(18)
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Keys.onReturnPressed: click()
        Keys.onEnterPressed: click()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: turn.down ? Theme.pressed : turn.hovered ? Theme.hover : "transparent"
            border.width: turn.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(14)
                height: width
                path: turn.path
                color: turn.hovered || turn.visualFocus ? Theme.ink : Theme.inkSoft
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: Math.max(1, Math.min(root.strings.length,
                                      Math.floor((root.width + columnSpacing) / (Theme.scaled(26) + columnSpacing))))
        columnSpacing: 4
        rowSpacing: 4

        // By number, so that a string turned keeps its buttons and the keyboard.
        Repeater {
            model: root.strings.length

            delegate: Rectangle {
                id: string

                required property int index
                /// 1 the highest, which is at the right.
                readonly property int number: root.strings.length - index
                readonly property string note: root.strings[index] ?? ""

                function turn(semitones: int) {
                    root.make(frets => root.document.turnString(root.track, number, semitones, frets));
                }

                objectName: "string" + number
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                implicitHeight: box.implicitHeight
                radius: Theme.radiusSmall
                color: "transparent"
                border.width: 1
                border.color: pointer.hovered ? Theme.faint : Theme.line
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("String %1: %2").arg(number).arg(note)

                HoverHandler {
                    id: pointer
                }

                ColumnLayout {
                    id: box

                    width: parent.width
                    spacing: 0

                    Turn {
                        objectName: "stringUp"
                        path: Icons.chevronUp
                        Accessible.name: qsTr("Raise string %1").arg(string.number)
                        onClicked: string.turn(1)
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: string.note.replace(/-?\d+$/, "").replace("#", "♯").replace(/^(.)b/, "$1♭")
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    Turn {
                        objectName: "stringDown"
                        path: Icons.chevronDown
                        Accessible.name: qsTr("Lower string %1").arg(string.number)
                        onClicked: string.turn(-1)
                    }
                }
            }
        }
    }

    ColumnLayout {
        objectName: "tuningKeeps"
        Layout.fillWidth: true
        visible: root.asks
        spacing: 6

        PlainLabel {
            Layout.fillWidth: true
            text: qsTr("When the tuning changes, keep:")
            font.pixelSize: Theme.fontSmall
            color: Theme.ink
            wrapMode: Text.Wrap
        }
        SegmentedControl {
            fontSize: Theme.fontSmall
            labels: [qsTr("The notes"), qsTr("The frets")]
            currentIndex: root.keepFrets ? 1 : 0
            onActivated: index => root.keep(index === 1)
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6

        PlainLabel {
            Layout.fillWidth: true
            text: qsTr("Capo")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            elide: Text.ElideRight
        }
        Stepper {
            id: capoField

            objectName: "tuningCapo"
            Accessible.name: qsTr("Capo")
            from: 0
            to: 24
            value: root.capo
            textFromValue: (value, locale) => value === 0 ? qsTr("None") : qsTr("Fret %1").arg(value)
            valueFromText: (text, locale) => text.trim() === qsTr("None") ? 0 : capoField.numberIn(text, locale)
            onValueModified: {
                root.apply(root.notes, value);
                value = Qt.binding(() => root.capo);
            }
        }
    }
}
