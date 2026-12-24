// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ChatController controller
    property int page: 0

    objectName: "chatSettings"
    title: qsTr("Chat settings")
    standardButtons: Dialog.Close
    focus: true
    width: Math.min(Theme.scaled(540), parent ? parent.width - 24 : Theme.scaled(540))
    height: Math.min(Theme.scaled(570), parent ? parent.height - 24 : Theme.scaled(570))
    onClosed: clearSecret()
    onPageChanged: scroll.contentItem.contentY = 0

    function clearSecret() {
        services.clearSecret();
    }

    function setPermission(tool: string, ask: bool) {
        const updated = controller.askTools.filter(item => item !== tool);
        if (ask)
            updated.push(tool);
        controller.askTools = updated;
    }

    component Caption: PlainLabel {
        Layout.fillWidth: true
        color: Theme.inkSoft
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
    }

    component Heading: PlainLabel {
        Layout.fillWidth: true
        color: Theme.ink
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
    }

    contentItem: ColumnLayout {
        spacing: Theme.scaled(12)

        SegmentedControl {
            id: tabs
            Layout.alignment: Qt.AlignHCenter
            labels: [qsTr("Chat"), qsTr("Permissions"), qsTr("Connection")]
            currentIndex: root.page
            sidePadding: Theme.scaled(8)
            onActivated: index => root.page = index
        }

        ScrollView {
            id: scroll
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            contentWidth: availableWidth
            rightPadding: 12 // the scroll bar's room
            ScrollBar.vertical: Scroll {}

            ColumnLayout {
                width: scroll.availableWidth
                spacing: Theme.scaled(10)

                ColumnLayout {
                    visible: root.page === 0
                    Layout.fillWidth: true
                    spacing: Theme.scaled(10)

                    Heading {
                        objectName: "chatDestination"
                        text: root.controller.destination || qsTr("No service selected")
                    }
                    Caption {
                        text: root.controller.usage
                        wrapMode: Text.WrapAnywhere
                    }

                    Repeater {
                        // By their place, so that an option set keeps the keyboard.
                        model: root.controller.options.length
                        delegate: ColumnLayout {
                            id: option
                            required property int index
                            /// The option as text, which changes only when it does.
                            readonly property string source: JSON.stringify(root.controller.options[index] ?? {})
                            readonly property var modelData: JSON.parse(source)
                            readonly property var choices: {
                                const list = [];
                                for (const entry of (modelData.options ?? [])) {
                                    if (entry.options)
                                        list.push(...entry.options);
                                    else if (entry.value !== undefined)
                                        list.push(entry);
                                }
                                return list;
                            }
                            visible: choices.length > 0
                            Layout.fillWidth: true
                            Heading {
                                id: optionName
                                text: option.modelData.name || option.modelData.id || ""
                            }
                            PopupComboBox {
                                popupWidthLimit: Math.min(Theme.scaled(240), root.availableWidth - 20)
                                enabled: !root.controller.busy
                                Accessible.name: optionName.text
                                model: option.choices.map(item => item.name || item.value)
                                readonly property int chosen: option.choices.findIndex(item => item.value === option.modelData.currentValue)
                                currentIndex: chosen
                                // A box given other choices starts at the first.
                                onModelChanged: currentIndex = Qt.binding(() => chosen)
                                onActivated: index => root.controller.setOption(option.modelData.id, option.choices[index].value)
                            }
                        }
                    }
                    Heading {
                        id: instructionsLabel
                        Layout.topMargin: Theme.scaled(6)
                        text: qsTr("Your instructions")
                    }
                    ScrollView {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(132)
                        clip: true
                        ScrollBar.vertical: Scroll {}
                        TextArea {
                            Accessible.name: instructionsLabel.text
                            enabled: !root.controller.busy
                            text: root.controller.instructions
                            textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.Wrap
                            color: Theme.ink
                            font.pixelSize: Theme.fontBody
                            placeholderText: qsTr("For example, use standard tuning.")
                            onTextChanged: {
                                if (activeFocus && root.controller.instructions !== text)
                                    root.controller.instructions = text;
                            }
                        }
                    }
                    Caption {
                        text: qsTr("Instructions apply to new chats. Leave passwords and keys out of this field.")
                    }
                }

                ColumnLayout {
                    visible: root.page === 1
                    Layout.fillWidth: true
                    enabled: !root.controller.busy
                    spacing: Theme.scaled(8)

                    Heading { text: qsTr("Score tools") }

                    Repeater {
                        model: [
                            { tool: "context", label: qsTr("Read the current place") },
                            { tool: "read", label: qsTr("Read measures") },
                            { tool: "find", label: qsTr("Search the score") },
                            { tool: "render", label: qsTr("Request a score image") },
                            { tool: "play", label: qsTr("Control playback") },
                            { tool: "view", label: qsTr("Change the view") }
                        ]
                        delegate: RowLayout {
                            id: permission
                            required property var modelData
                            Layout.fillWidth: true
                            PlainLabel {
                                Layout.fillWidth: true
                                text: permission.modelData.label
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }
                            PopupComboBox {
                                Accessible.name: permission.modelData.label
                                model: [qsTr("Allow"), qsTr("Ask")]
                                currentIndex: root.controller.askTools.includes(permission.modelData.tool) ? 1 : 0
                                onActivated: index => root.setPermission(permission.modelData.tool, index === 1)
                            }
                        }
                    }
                    CheckBox {
                        text: qsTr("Always allow edits for this service")
                        Accessible.name: text
                        enabled: root.controller.destination.length > 0
                        checked: root.controller.allowEditsForService
                        onClicked: root.controller.allowEditsForService = checked
                    }
                    Caption { text: qsTr("Saving, exporting and opening files always require your approval.") }

                    Heading {
                        Layout.topMargin: Theme.scaled(6)
                        text: qsTr("Other programs")
                    }
                    CheckBox {
                        text: qsTr("Share tools with local programs")
                        Accessible.name: text
                        checked: root.controller.externalEnabled
                        onClicked: root.controller.externalEnabled = checked
                    }
                    Caption { text: qsTr("While sharing is on, tools remain available even when the chat is closed.") }
                    Field {
                        Layout.fillWidth: true
                        visible: root.controller.externalEnabled
                        readOnly: true
                        text: root.controller.externalCommand
                        Accessible.name: qsTr("Command to paste in the other program")
                        onActiveFocusChanged: if (activeFocus) selectAll()
                    }
                }

                ChatServices {
                    id: services
                    Layout.fillWidth: true
                    visible: root.page === 2
                    controller: root.controller
                    onSelected: root.close()
                }
            }
        }
    }
}
