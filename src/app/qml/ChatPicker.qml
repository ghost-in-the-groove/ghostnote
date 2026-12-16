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

    contentItem: ColumnLayout {
        Label {
            text: qsTr("Choose where to send messages")
            font.pixelSize: Theme.fontTitle
            font.bold: true
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: picker.controller.choices
            delegate: ItemDelegate {
                id: choice
                required property var modelData
                required property int index
                width: ListView.view.width
                text: modelData.name
                Accessible.name: text
                contentItem: Label {
                    textFormat: Text.PlainText
                    text: choice.text + (choice.modelData.installed ? "" : "\n" + choice.modelData.install)
                    wrapMode: Text.WrapAnywhere
                }
                onClicked: {
                    if (!modelData.installed)
                        return;
                    if (modelData.url && !modelData.tokens) {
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
        TextField {
            id: address
            Layout.fillWidth: true
            placeholderText: qsTr("Chat completions URL")
            Accessible.name: placeholderText
        }
        RowLayout {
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
            id: key
            Layout.fillWidth: true
            echoMode: TextInput.Password
            placeholderText: qsTr("Optional API key")
            Accessible.name: placeholderText
        }
        Button {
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
