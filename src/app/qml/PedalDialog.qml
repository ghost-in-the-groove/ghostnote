// SPDX-License-Identifier: AGPL-3.0-or-later
// A foot pedal through MIDI (ADR-0199): the input it is plugged into, and for
// each action the press that asks for it, learned by pressing the pedal.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property PedalController pedal

    readonly property var actions: [
        { name: "play-pause", label: qsTr("Play or pause") },
        { name: "next-page", label: qsTr("Next page") },
        { name: "previous-page", label: qsTr("Previous page") }
    ]
    readonly property real textWidth: Math.min(420, (parent ? parent.width : 520) - 120)

    objectName: "pedalDialog"
    title: qsTr("MIDI pedal")
    standardButtons: Dialog.Close
    onOpened: pedal.refreshInputs()
    onClosed: pedal.cancelLearning()

    ColumnLayout {
        spacing: 10

        Label {
            Layout.preferredWidth: root.textWidth
            text: qsTr("A pedal that types Page Down and Page Up turns the pages without this.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
        }
        RowLayout {
            spacing: 8

            Label {
                text: qsTr("Input")
                color: Theme.ink
            }
            Picker {
                objectName: "pedalInputPicker"
                Layout.preferredWidth: 260
                takesFocus: false
                Accessible.name: qsTr("Input")
                // None first, then the inputs connected; one chosen before
                // that is not connected now stays chosen, by its id.
                readonly property var ids: {
                    const ids = [""].concat(root.pedal.inputs.map(input => input.id));
                    if (root.pedal.input.length > 0 && ids.indexOf(root.pedal.input) < 0)
                        ids.push(root.pedal.input);
                    return ids;
                }
                model: ids.map((id, index) => {
                    if (index === 0)
                        return qsTr("None");
                    const input = root.pedal.inputs.find(one => one.id === id);
                    return input ? input.name : id;
                })
                currentIndex: Math.max(0, ids.indexOf(root.pedal.input))
                onActivated: index => root.pedal.input = ids[index]
            }
            TextButton {
                text: qsTr("Look again")
                onClicked: root.pedal.refreshInputs()
            }
        }
        PlainLabel {
            Layout.preferredWidth: root.textWidth
            visible: root.pedal.errorMessage.length > 0 || root.pedal.inputs.length === 0
            text: root.pedal.errorMessage.length > 0 ? root.pedal.errorMessage
                                                     : qsTr("No MIDI input is connected.")
            wrapMode: Text.Wrap
            color: root.pedal.errorMessage.length > 0 ? Theme.dangerInk : Theme.inkSoft
        }
        GridLayout {
            columns: 4
            columnSpacing: 10
            rowSpacing: 6

            Repeater {
                model: root.actions

                delegate: Label {
                    required property var modelData
                    required property int index

                    Layout.row: index
                    Layout.column: 0
                    text: modelData.label
                    color: Theme.ink
                }
            }
            Repeater {
                model: root.actions

                delegate: Label {
                    required property var modelData
                    required property int index

                    readonly property bool learning: root.pedal.learning === modelData.name
                    readonly property string trigger: root.pedal.triggers[modelData.name] ?? ""

                    Layout.row: index
                    Layout.column: 1
                    Layout.preferredWidth: 150
                    text: learning ? qsTr("Press the pedal…")
                                   : trigger.length > 0 ? trigger : qsTr("Nothing")
                    color: learning ? Theme.accentInk : trigger.length > 0 ? Theme.ink : Theme.inkSoft
                }
            }
            Repeater {
                model: root.actions

                delegate: TextButton {
                    required property var modelData
                    required property int index

                    readonly property bool learning: root.pedal.learning === modelData.name

                    Layout.row: index
                    Layout.column: 2
                    objectName: "pedalLearn-" + modelData.name
                    enabled: root.pedal.listening
                    text: learning ? qsTr("Cancel") : qsTr("Learn")
                    onClicked: learning ? root.pedal.cancelLearning()
                                        : root.pedal.learn(modelData.name)
                }
            }
            Repeater {
                model: root.actions

                delegate: TextButton {
                    required property var modelData
                    required property int index

                    Layout.row: index
                    Layout.column: 3
                    enabled: (root.pedal.triggers[modelData.name] ?? "").length > 0
                    text: qsTr("Clear")
                    onClicked: root.pedal.clear(modelData.name)
                }
            }
        }
    }
}
