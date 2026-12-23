// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Popup {
    id: picker

    required property ChatController controller
    anchors.centerIn: parent
    width: Math.min(parent.width, Theme.scaled(346))
    height: Math.min(parent.height, Theme.scaled(540))
    modal: true
    focus: true
    Overlay.modal: Rectangle {
        color: Theme.scrim
    }
    onOpened: controller.discover()
    padding: Theme.scaled(14)
    background: Rectangle {
        color: Theme.surface
        radius: Theme.scaled(14)
        border.color: Theme.line
    }

    contentItem: ColumnLayout {
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Choose a service")
                color: Theme.ink
                font.pixelSize: Theme.fontTitle
                font.bold: true
                wrapMode: Text.Wrap
            }
            IconButton { iconPath: Icons.close; tip: qsTr("Close"); onClicked: picker.close() }
        }
        Label {
            Layout.fillWidth: true
            visible: picker.controller.destination.length > 0
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
            text: qsTr("Changing services starts a new chat. Your draft stays here.")
            wrapMode: Text.Wrap
        }
        ListView {
            id: services
            ScrollBar.vertical: ScrollBar {}
            FocusFollower {
                view: services
            }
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
                width: ListView.view.width - Theme.scaled(8)
                text: modelData.name
                enabled: modelData.installed
                Accessible.name: enabled ? text : qsTr("%1 is not installed").arg(text)
                highlighted: choice.text === picker.controller.destination
                contentItem: RowLayout {
                    ChatMark { service: choice.modelData.url || choice.text }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: choice.Accessible.name
                            color: choice.enabled ? Theme.ink : Theme.inkSoft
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
                    if (highlighted) {
                        picker.close();
                        return;
                    }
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
            onCheckedChanged: Qt.callLater(services.positionViewAtBeginning)
            text: checked ? qsTr("Back") : qsTr("Local or other model")
        }
        Field {
            visible: custom.checked
            id: address
            Layout.fillWidth: true
            placeholderText: qsTr("Chat completions URL")
            Accessible.name: placeholderText
        }
        RowLayout {
            visible: custom.checked
            Layout.fillWidth: true
            Field {
                id: modelField
                Layout.fillWidth: true
                placeholderText: qsTr("Model")
                Accessible.name: placeholderText
            }
            Field {
                id: tokens
                Layout.preferredWidth: Theme.scaled(100)
                placeholderText: qsTr("Tokens")
                Accessible.name: qsTr("Context size in tokens")
                validator: IntValidator { bottom: 1; locale: "C" }
            }
        }
        Field {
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
            enabled: address.text.trim().length > 0 && modelField.text.trim().length > 0 && tokens.acceptableInput
            onClicked: {
                picker.controller.chooseServer(address.text.trim(), modelField.text.trim(), Number(tokens.text), key.text);
                key.clear();
                picker.close();
            }
        }
    }
    onClosed: key.clear()
}
