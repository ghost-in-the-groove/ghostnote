// SPDX-License-Identifier: AGPL-3.0-or-later
// The volume and pan of the caret's track at the caret's beat (ADR-0193): for
// each, a fader at its value there, a chip that makes the beat's change move
// on to the next change, and a cross that takes the change away. Letting go
// of a fader sets a change at the beat. Each is one undo step, heard at once;
// the song panel's faders keep setting the values at the start of the song.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document

    readonly property var mix: document.caretMix
    readonly property bool room: mix.room === true
    readonly property color hue: Theme.trackHue(mix.track ?? 0)

    /// A pan as a few letters: "L 30", "C", "R 30".
    function panText(value: real): string {
        const percent = Math.round(Math.abs(value) * 100);
        if (percent === 0)
            return qsTr("C", "pan centre");
        return value < 0 ? qsTr("L %1", "pan left").arg(percent) : qsTr("R %1", "pan right").arg(percent);
    }

    // Volume or pan: its name, a fader at its value at the beat, the value, a
    // chip for a gradual change and a cross while the beat has a change.
    component MixLine: RowLayout {
        id: line

        required property string parameter
        required property string name
        required property string removeTip
        property bool centred: false
        /// What the document says of it at the caret's beat.
        readonly property var at: root.mix[parameter] ?? ({})
        readonly property bool here: at.here === true

        Layout.fillWidth: true
        spacing: 6

        Label {
            Layout.preferredWidth: 72
            text: line.name
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            elide: Text.ElideRight
        }
        Fader {
            id: fader

            objectName: line.parameter + "Fader"
            Layout.fillWidth: true
            enabled: root.room
            tint: root.hue
            centred: line.centred
            from: line.centred ? -1 : 0
            to: 1
            value: line.at.value ?? 0
            tip: line.name
            onReleased: root.document.setCaretMix(line.parameter, value)
        }
        Label {
            Layout.preferredWidth: 44
            horizontalAlignment: Text.AlignRight
            text: line.centred ? root.panText(fader.value)
                               : qsTr("%1 %").arg(Math.round(fader.value * 100))
            font.pixelSize: Theme.fontSmall
            font.features: {
                "tnum": 1
            }
            color: line.here ? Theme.ink : Theme.inkSoft
        }
        Chip {
            text: qsTr("Gradual")
            enabled: line.here
            on: line.at.gradual === true
            tip: qsTr("Move from here to the next change")
            onClicked: root.document.setCaretMixGradual(line.parameter, !on)
        }
        // Kept in its place while there is nothing to take away, so that the
        // chip beside it never moves.
        IconButton {
            implicitWidth: Theme.toolSmall
            implicitHeight: Theme.toolSmall
            padding: 6
            enabled: line.here
            opacity: line.here ? 1.0 : 0.0
            iconPath: Icons.close
            tip: line.removeTip
            onClicked: root.document.removeCaretMix(line.parameter)
        }
    }

    width: 380
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    contentItem: ColumnLayout {
        spacing: 8

        RowLayout {
            Layout.fillWidth: true

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Volume and pan")
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }
                PlainLabel {
                    Layout.fillWidth: true
                    text: qsTr("%1 · measure %2").arg(root.mix.trackName ?? "").arg(root.mix.measure ?? 1)
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                }
            }
            IconButton {
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        MixLine {
            parameter: "volume"
            name: qsTr("Volume")
            removeTip: qsTr("Remove the volume change")
        }
        MixLine {
            parameter: "pan"
            name: qsTr("Pan")
            removeTip: qsTr("Remove the pan change")
            centred: true
        }

        Label {
            Layout.fillWidth: true
            text: root.room ? qsTr("From this beat on. The song panel's faders set the start of the song.")
                            : qsTr("This beat starts past the end of its measure: put the caret on an earlier one.")
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            wrapMode: Text.Wrap
        }
    }
}
