// SPDX-License-Identifier: AGPL-3.0-or-later
// A foot pedal through MIDI (ADR-0199): the input it is plugged into, for each
// action the press that asks for it, learned by pressing the pedal, and for
// each macro of the rig at the caret the controller that moves it, learned by
// moving the pedal, with its range and its live value (ADR-0441).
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

    // As tall as the dialog, which the window's height bounds: the list of
    // macros gives way.
    contentItem: ColumnLayout {
        spacing: 10

        PreviewCard {
            objectName: "pedalPreview"
            Layout.preferredWidth: root.textWidth
            Layout.fillWidth: true
            readonly property int candidate: input.popup.visible ? input.highlightedIndex : input.currentIndex
            readonly property bool pending: candidate >= 0 && candidate !== input.currentIndex
            readonly property var action: root.actions.find(one => one.name === root.pedal.learning)
            readonly property int learned: root.actions.filter(one => !!root.pedal.triggers[one.name]).length
            icon: Icons.keyboardKeys
            title: action ? action.label
                : pending ? input.textAt(candidate)
                : root.pedal.inputName || qsTr("No MIDI input")
            detail: action ? qsTr("Press the pedal…")
                : pending && candidate === 0 ? qsTr("Disconnect the pedal")
                : !pending && !root.pedal.listening ? qsTr("Page Up and Page Down still turn pages.")
                : qsTr("%1 of %2 actions assigned").arg(learned).arg(root.actions.length)
        }

        RowLayout {
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("Input")
                color: Theme.ink
            }
            PopupComboBox {
                id: input

                objectName: "pedalInputPicker"
                popupWidthLimit: Theme.scaled(204)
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
            visible: root.pedal.errorMessage.length > 0
            text: root.pedal.errorMessage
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
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }
        Label {
            text: qsTr("Macros")
            color: Theme.ink
            font.weight: Font.DemiBold
        }
        PlainLabel {
            Layout.preferredWidth: root.textWidth
            visible: root.pedal.macros.length > 0
            text: qsTr("Pedal movements affect playback only.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
        }
        PlainLabel {
            objectName: "pedalMacroProblem"
            Layout.preferredWidth: root.textWidth
            visible: text.length > 0
            text: root.pedal.macroProblem
            wrapMode: Text.Wrap
            color: Theme.dangerInk
        }
        PlainLabel {
            objectName: "pedalMacrosEmpty"
            Layout.preferredWidth: root.textWidth
            visible: root.pedal.macros.length === 0 && root.pedal.macroProblem.length === 0
            text: qsTr("The rig at the caret has no macro.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
        }
        ListView {
            id: macroList

            objectName: "pedalMacroList"
            Layout.fillWidth: true
            Layout.preferredWidth: root.textWidth
            Layout.preferredHeight: Math.min(contentHeight, 250)
            Layout.maximumHeight: Layout.preferredHeight
            Layout.minimumHeight: Math.min(contentHeight, 90)
            Layout.fillHeight: true
            visible: count > 0
            clip: true
            spacing: 8
            model: root.pedal.macros
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}

            delegate: ColumnLayout {
                id: macro

                required property var modelData

                readonly property int slot: modelData.slot
                readonly property string title: modelData.name.length > 0
                                                ? modelData.name : qsTr("Macro %1").arg(slot + 1)
                readonly property bool learning: root.pedal.learning === "macro:" + slot
                readonly property bool assigned: modelData.controller.length > 0
                // The range is read again as it is set, without the list
                // being made anew under the hand that sets it.
                readonly property int heel: (root.pedal.rangeVersion, root.pedal.macroHeel(slot))
                readonly property int toe: (root.pedal.rangeVersion, root.pedal.macroToe(slot))
                readonly property real value: root.pedal.macroValues[slot] ?? 0
                readonly property bool held: ((root.pedal.heldSlots >> slot) & 1) === 1

                width: ListView.view.width - 12
                spacing: 4

                RowLayout {
                    spacing: 8

                    PlainLabel {
                        Layout.preferredWidth: 110
                        text: macro.title
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.preferredWidth: 120
                        text: macro.learning ? qsTr("Move the pedal…")
                                             : macro.assigned ? macro.modelData.controller
                                                              : qsTr("Nothing")
                        color: macro.learning ? Theme.accentInk
                                              : macro.assigned ? Theme.ink : Theme.inkSoft
                    }
                    TextButton {
                        objectName: "pedalLearnMacro-" + macro.slot
                        enabled: root.pedal.listening
                        text: macro.learning ? qsTr("Cancel") : qsTr("Learn")
                        Accessible.name: macro.learning
                                         ? qsTr("Cancel learning %1").arg(macro.title)
                                         : qsTr("Learn a controller for %1").arg(macro.title)
                        onClicked: macro.learning ? root.pedal.cancelLearning()
                                                  : root.pedal.learnMacro(macro.slot)
                    }
                    TextButton {
                        objectName: "pedalClearMacro-" + macro.slot
                        enabled: macro.assigned
                        text: qsTr("Clear")
                        Accessible.name: qsTr("Clear the controller of %1").arg(macro.title)
                        onClicked: root.pedal.clearMacro(macro.slot)
                    }
                }
                RowLayout {
                    enabled: macro.assigned
                    spacing: 8

                    Label {
                        text: qsTr("Heel")
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                    }
                    Stepper {
                        id: heelStepper

                        objectName: "pedalMacroHeel-" + macro.slot
                        from: 0
                        to: 100
                        stepSize: 5
                        textFromValue: (value, locale) => qsTr("%1 %").arg(value)
                        Accessible.name: qsTr("%1 with the pedal up, in percent").arg(macro.title)
                        onValueModified: root.pedal.setMacroRange(macro.slot, value, toeStepper.value)
                    }
                    Binding {
                        target: heelStepper
                        property: "value"
                        value: macro.heel
                    }
                    Label {
                        text: qsTr("Toe")
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                    }
                    Stepper {
                        id: toeStepper

                        objectName: "pedalMacroToe-" + macro.slot
                        from: 0
                        to: 100
                        stepSize: 5
                        textFromValue: (value, locale) => qsTr("%1 %").arg(value)
                        Accessible.name: qsTr("%1 with the pedal down, in percent").arg(macro.title)
                        onValueModified: root.pedal.setMacroRange(macro.slot, heelStepper.value, value)
                    }
                    Binding {
                        target: toeStepper
                        property: "value"
                        value: macro.toe
                    }
                    Chip {
                        objectName: "pedalMacroInvert-" + macro.slot
                        text: qsTr("Invert")
                        on: macro.toe < macro.heel
                        Accessible.name: qsTr("Invert %1").arg(macro.title)
                        onClicked: root.pedal.setMacroRange(macro.slot, macro.toe, macro.heel)
                    }
                }
                // The pedal travel and the current value can differ when a macro
                // has been turned by hand. Keep them visible independently.
                Rectangle {
                    objectName: "pedalMacroValue-" + macro.slot
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Layout.bottomMargin: 5
                    implicitHeight: 6
                    radius: 3
                    color: Theme.line
                    Accessible.role: Accessible.ProgressBar
                    Accessible.name: qsTr("Value of %1").arg(macro.title)
                    Accessible.description: qsTr("%1 percent").arg(Math.round(macro.value * 100))

                    Rectangle {
                        visible: macro.assigned
                        x: parent.width * Math.min(macro.heel, macro.toe) / 100
                        width: parent.width * Math.abs(macro.heel - macro.toe) / 100
                        height: parent.height
                        radius: parent.radius
                        color: Qt.alpha(Theme.accentInk, 0.45)
                    }
                    Rectangle {
                        x: (parent.width - width) * Math.max(0, Math.min(1, macro.value))
                        anchors.verticalCenter: parent.verticalCenter
                        width: 12
                        height: 12
                        radius: 6
                        color: macro.held ? Theme.accent : Theme.inkSoft
                        border.color: Theme.surface
                    }
                }
                PlainLabel {
                    Layout.preferredWidth: root.textWidth
                    visible: text.length > 0
                    text: macro.modelData.problem
                    wrapMode: Text.Wrap
                    color: Theme.dangerInk
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }
}
