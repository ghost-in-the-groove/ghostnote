// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's tuning and capo (ADR-0046): a preset or open strings typed from the
// lowest, the capo's fret, and whether a change keeps the sound or the frets.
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

    readonly property string preset: info.tuningPreset ?? ""
    readonly property string notes: info.tuning ?? ""
    readonly property int capo: info.capo ?? 0

    function apply(tuning: string, capo: int) {
        confirmation.request(tuning, capo, root.keepFrets);
    }

    RetuneDialog {
        id: confirmation
        document: root.document
        track: root.track
    }

    spacing: 6

    component FieldLabel: PlainLabel {
        Layout.preferredWidth: 70
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        elide: Text.ElideRight
    }

    TuningPicker {
        Layout.fillWidth: true
        Layout.maximumWidth: Theme.scaled(238)
        presets: root.document.tuningPresets
        family: root.info.tuningFamily ?? ""
        preset: root.preset
        notes: root.notes
        onSelected: tuning => root.apply(tuning, root.capo)
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6

        FieldLabel {
            text: qsTr("Strings")
        }
        Field {
            id: notesField

            Accessible.name: qsTr("Strings")
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.scaled(222)
            text: root.notes
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: qsTr("Open strings from the lowest; Enter applies them")
            onAccepted: {
                if (text.trim() !== root.notes) {
                    root.apply(text, root.capo);
                }
                text = Qt.binding(() => root.notes);
            }
        }
    }

    StringPreview {
        Layout.fillWidth: true
        Layout.maximumWidth: Theme.scaled(300)
        visible: notesField.activeFocus && notesField.text !== root.notes
        before: root.notes
        notes: notesField.text
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6

        FieldLabel {
            text: qsTr("Capo")
        }
        Stepper {
            id: capoField

            Accessible.name: qsTr("Capo")
            from: 0
            to: 24
            value: root.capo
            textFromValue: (value, locale) => value === 0 ? qsTr("None") : qsTr("Fret %1").arg(value)
            valueFromText: (text, locale) => {
                const digits = text.replace(/[^0-9]/g, "");
                return digits === "" ? 0 : parseInt(digits);
            }
            onValueModified: {
                root.apply(root.notes, value);
                value = Qt.binding(() => root.capo);
            }
        }
    }

    Label {
        Layout.fillWidth: true
        text: qsTr("What should stay the same?")
        color: Theme.ink
        font.pixelSize: Theme.fontSmall
    }
    SegmentedControl {
        labels: [qsTr("Pitches"), qsTr("Fret positions")]
        currentIndex: root.keepFrets ? 1 : 0
        onActivated: index => root.keepFrets = index === 1
    }
    Label {
        Layout.fillWidth: true
        text: root.keepFrets ? qsTr("Keep the fingering. The notes may sound different.")
                             : qsTr("Keep the sound. Notes may move to different strings or frets.")
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }
}
