// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Popup {
    id: picker

    required property ChatController controller
    anchors.centerIn: parent
    width: Math.min(parent.width, Theme.scaled(420))
    height: Math.min(parent.height, Theme.scaled(540))
    modal: true
    focus: true
    onOpened: controller.discover()
    padding: Theme.scaled(14)
    background: Rectangle {
        color: Theme.surface
        radius: Theme.scaled(14)
        border.color: Theme.line
    }

    contentItem: ColumnLayout {
        Label {
            text: qsTr("Choose where to send messages")
            font.pixelSize: Theme.fontTitle
            font.bold: true
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        ListView {
            id: services
            ScrollBar.vertical: ScrollBar {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: picker.controller.choices
            delegate: ItemDelegate {
                id: choice
                required property var modelData
                required property int index
                readonly property bool other: !!modelData.url || modelData.name === "OpenCode"
                visible: other === custom.checked
                height: visible ? implicitHeight : 0
                width: ListView.view.width
                text: modelData.name
                Accessible.name: text
                highlighted: choice.text === picker.controller.destination
                contentItem: RowLayout {
                    ChatMark { service: choice.modelData.url || choice.text }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: choice.text
                            color: Theme.ink
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: !choice.modelData.installed
                            textFormat: Text.PlainText
                            color: Theme.inkSoft
                            font.pixelSize: Theme.fontSmall
                            text: choice.modelData.install || ""
                            wrapMode: Text.WrapAnywhere
                        }
                    }
                    Icon { visible: choice.highlighted; path: Icons.check; color: Theme.accentInk }
                }
                onClicked: {
                    if (!modelData.installed)
                        return;
                    if (modelData.url && !modelData.tokens) {
                        custom.checked = true;
                        address.text = modelData.url;
                        modelField.text = modelData.model;
                        tokens.forceActiveFocus();
                        return;
                    }
                    picker.controller.choose(index);
                    picker.close();
                }
            }
        }
        Button {
            id: custom
            Layout.fillWidth: true
            checkable: true
            onCheckedChanged: services.positionViewAtBeginning()
            text: checked ? qsTr("Back") : qsTr("Local or other model")
        }
        TextField {
            visible: custom.checked
            id: address
            Layout.fillWidth: true
            placeholderText: qsTr("Chat completions URL")
            Accessible.name: placeholderText
        }
        RowLayout {
            visible: custom.checked
            Layout.fillWidth: true
            TextField {
                id: modelField
                Layout.fillWidth: true
                placeholderText: qsTr("Model")
                Accessible.name: placeholderText
            }
            TextField {
                id: tokens
                Layout.preferredWidth: Theme.scaled(100)
                placeholderText: qsTr("Context")
                Accessible.name: qsTr("Context size in tokens")
                validator: IntValidator { bottom: 1 }
            }
        }
        TextField {
            visible: custom.checked
            id: key
            Layout.fillWidth: true
            echoMode: TextInput.Password
            placeholderText: qsTr("Optional API key")
            Accessible.name: placeholderText
        }
        Button {
            visible: custom.checked
            text: qsTr("Use server")
            enabled: address.text.length > 0 && modelField.text.length > 0 && tokens.acceptableInput
            onClicked: {
                picker.controller.chooseServer(address.text, modelField.text, Number(tokens.text), key.text);
                key.clear();
                picker.close();
            }
        }
    }
    onClosed: key.clear()
}
