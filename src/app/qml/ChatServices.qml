// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property ChatController controller
    signal selected()
    spacing: Theme.scaled(8)
    enabled: !controller.busy

    function clearSecret() {
        key.clear();
    }

    PlainLabel {
        Layout.fillWidth: true
        text: qsTr("Chat completions server")
        font.weight: Font.DemiBold
        font.pixelSize: Theme.fontTitle
        color: Theme.ink
    }
    PlainLabel {
        Layout.fillWidth: true
        text: qsTr("Use HTTPS or a server on this machine. Choosing a connection starts a new chat.")
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }

    GridLayout {
        Layout.fillWidth: true
        columns: root.width < Theme.scaled(380) ? 1 : 2
        columnSpacing: Theme.scaled(12)
        rowSpacing: Theme.scaled(6)

        PlainLabel {
            id: endpointLabel
            text: qsTr("Endpoint URL")
            color: Theme.ink
        }
        Field {
            id: endpoint
            Layout.fillWidth: true
            placeholderText: qsTr("https://example.org/v1/chat/completions")
            Accessible.name: endpointLabel.text
        }
        PlainLabel {
            id: modelLabel
            text: qsTr("Model")
            color: Theme.ink
        }
        Field {
            id: modelName
            Layout.fillWidth: true
            Accessible.name: modelLabel.text
        }
        PlainLabel {
            id: windowLabel
            text: qsTr("Context (tokens)")
            color: Theme.ink
        }
        Field {
            id: tokens
            Layout.fillWidth: true
            Accessible.name: windowLabel.text
            inputMethodHints: Qt.ImhDigitsOnly
            validator: IntValidator { bottom: 1; top: 1048576; locale: "C" }
        }
        PlainLabel {
            id: keyLabel
            text: qsTr("API key")
            color: Theme.ink
        }
        Field {
            id: key
            objectName: "chatApiKey"
            Layout.fillWidth: true
            Accessible.name: keyLabel.text
            placeholderText: qsTr("Optional")
            echoMode: TextInput.Password
            maximumLength: 4096
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
        }
    }

    PlainLabel {
        Layout.fillWidth: true
        text: qsTr("Keys stay in your system keychain. If it is unavailable, the key lasts until you quit.")
        wrapMode: Text.Wrap
        color: Theme.inkSoft
        font.pixelSize: Theme.fontSmall
    }
    RowLayout {
        Layout.fillWidth: true
        TextButton {
            text: qsTr("Use server")
            kind: "main"
            enabled: endpoint.text.trim().length > 0 && modelName.text.trim().length > 0
                     && tokens.acceptableInput && Number(tokens.text) > 0
            onClicked: {
                root.controller.chooseServer(endpoint.text.trim(), modelName.text.trim(),
                                             Number(tokens.text), key.text);
                root.clearSecret();
                root.selected();
            }
        }
        TextButton {
            text: qsTr("Forget current key")
            kind: "danger"
            enabled: root.controller.destination.length > 0
            onClicked: {
                root.clearSecret();
                root.controller.eraseKey();
            }
        }
    }

    PlainLabel {
        Layout.topMargin: Theme.scaled(8)
        text: qsTr("Custom ACP program")
        font.weight: Font.DemiBold
        font.pixelSize: Theme.fontTitle
        color: Theme.ink
    }
    RowLayout {
        Layout.fillWidth: true
        Field {
            id: command
            Layout.fillWidth: true
            placeholderText: qsTr("Command and arguments")
            Accessible.name: placeholderText
        }
        TextButton {
            text: qsTr("Use program")
            enabled: command.text.trim().length > 0
            onClicked: {
                root.controller.chooseCustom(command.text.trim());
                root.selected();
            }
        }
    }
}
