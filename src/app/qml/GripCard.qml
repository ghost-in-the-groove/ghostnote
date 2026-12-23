// SPDX-License-Identifier: AGPL-3.0-or-later
// The number a grip of the caret's measure drags (ADR-0152), to step or type:
// the room before a column in staff spaces, or the measure's spacing in
// percent. Each change is one undo step, as a key's.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    /// The grip it was opened for: a map of ScoreDocument::caretGrips().
    property var grip: ({})
    readonly property bool room: grip.kind === "room"

    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    contentItem: ColumnLayout {
        spacing: 6

        MeasureStrip {
            visible: !root.room
            Layout.fillWidth: true
            mark: root.document.caretMeasure + 1
            first: Math.max(1, mark - 1)
            count: root.document.measureCount - first + 1
            widthPercent: stepper.value
        }

        // Zero stays put. Negative room moves the column to its left.
        Item {
            visible: root.room
            Layout.fillWidth: true
            implicitHeight: Theme.scaled(26)
            readonly property real zero: width / 6
            readonly property real offset: width * stepper.value / 48

            Rectangle {
                width: parent.width
                height: 1
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.line
            }
            Rectangle {
                x: parent.zero
                width: 1
                height: parent.height
                color: Theme.inkSoft
            }
            Rectangle {
                x: parent.zero + Math.min(parent.offset, 0)
                width: Math.abs(parent.offset)
                height: 4
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.accent
            }
            Rectangle {
                x: parent.zero + parent.offset - width / 2
                height: parent.height
                width: 4
                radius: 2
                color: Theme.accentInk
            }
        }

        RowLayout {
            spacing: 10

            Label {
                Layout.fillWidth: true
                text: root.room ? qsTr("Room before the beat") : qsTr("Measure spacing")
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            Stepper {
                id: stepper

                objectName: "gripStepper"
                Layout.preferredWidth: Theme.scaled(118)
                // Room in quarter staff spaces shown as staff spaces; spacing in
                // percent, ten at a step.
                from: root.room ? -8 : 50
                to: root.room ? 40 : 200
                stepSize: root.room ? 1 : 10
                value: root.grip.value ?? 0
                textFromValue: (value, locale) => root.room
                               ? Number(value / 4).toLocaleString(locale, "f", 2)
                               : qsTr("%1 %").arg(value)
                valueFromText: (text, locale) => {
                    try {
                        const number = Number.fromLocaleString(locale, text.replace("%", "").trim());
                        // Nothing typed leaves it as it is.
                        if (isNaN(number))
                            return value;
                        return Math.round(root.room ? number * 4 : number);
                    } catch (error) {
                        return value;
                    }
                }
                validator: RegularExpressionValidator {
                    regularExpression: /-?[0-9]*([.,][0-9]*)?\s*%?/
                }
                Accessible.name: root.room ? qsTr("Room before the beat") : qsTr("Measure spacing")
                onValueModified: {
                    if (root.room)
                        root.document.setColumnRoom(root.grip.column, value);
                    else
                        root.document.setMeasureSpacing(value);
                }
            }
        }
    }
}
