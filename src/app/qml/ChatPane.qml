// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: pane

    readonly property alias chatSession: controller
    required property DocumentSet songs
    required property AudioController transport
    readonly property bool canSend: !controller.busy && input.text.trim().length > 0
                                    && controller.destination.length > 0
    readonly property bool canStop: controller.busy
    readonly property bool canUndo: !controller.busy && thread.count > 0
    signal closeRequested
    signal fileRequested(string action, string format)

    color: Theme.surface
    function compose(prompt: string) {
        if (prompt.length)
            input.text = prompt;
        input.forceActiveFocus();
    }

    function run(command: string) {
        switch (command) {
        case "chat.new": controller.newChat(); input.clear(); break;
        case "chat.history": history.open(); break;
        case "chat.stop": controller.stop(); break;
        case "chat.undo": controller.undo(); break;
        case "chat.settings": settings.open(); break;
        case "chat.context": break;
        case "chat.send":
            if (canSend && controller.send(input.text.trim()))
                input.clear();
            break;
        }
    }

    ChatController {
        id: controller
        objectName: "chatController"
        onFileRequested: (action, format) => pane.fileRequested(action, format)
    }
    Component.onCompleted: controller.attach(songs, transport)
    ChatPicker {
        id: picker
        controller: pane.chatSession
    }
    Popup {
        id: settings
        anchors.centerIn: parent
        Label { text: controller.usage }
    }
    Popup {
        id: history
        anchors.centerIn: parent
        width: pane.width
        height: Math.min(pane.height, Theme.scaled(460))
        modal: true
        focus: true
        onOpened: previous.model = controller.history()
        contentItem: ColumnLayout {
            Label { text: qsTr("Chat history"); font.bold: true }
            ListView {
                id: previous
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                delegate: RowLayout {
                    required property string modelData
                    required property int index
                    width: previous.width
                    ItemDelegate {
                        Layout.fillWidth: true
                        text: parent.modelData
                        contentItem: Label { text: parent.text; textFormat: Text.PlainText; elide: Text.ElideRight }
                        onClicked: { controller.openHistory(parent.index); history.close(); }
                    }
                    IconButton {
                        iconPath: Icons.trash
                        tip: qsTr("Delete chat")
                        onClicked: { controller.removeHistory(parent.index); previous.model = controller.history(); }
                    }
                }
            }
            Button { text: qsTr("Delete all chats"); enabled: previous.count > 0; onClicked: confirmDelete.open() }
        }
    }
    Dialog {
        id: confirmDelete
        title: qsTr("Delete all chats?")
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: { controller.removeHistory(-1); history.close(); }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.scaled(12)
        spacing: Theme.scaled(8)
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Chat")
                font.pixelSize: Theme.fontTitle
                font.bold: true
                color: Theme.ink
                Layout.fillWidth: true
            }
            IconButton { iconPath: Icons.plus; tip: qsTr("New chat"); enabled: !controller.busy; onClicked: pane.run("chat.new") }
            IconButton { iconPath: Icons.open; tip: qsTr("Chat history"); enabled: !controller.busy; onClicked: history.open() }
            IconButton { iconPath: Icons.more; tip: qsTr("Chat settings"); onClicked: settings.open() }
            IconButton { iconPath: Icons.close; tip: qsTr("Close chat"); onClicked: pane.closeRequested() }
        }
        Button {
            objectName: "chatPicker"
            Layout.fillWidth: true
            text: controller.destination || qsTr("Choose a service")
            enabled: !controller.busy
            onClicked: picker.open()
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
            textFormat: Text.PlainText
            text: controller.destination ? qsTr("Messages go to %1").arg(controller.destination)
                                         : qsTr("Choose a service before sending a message.")
        }
        ChatThread {
            id: thread
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: controller.messages
            Label {
                anchors.centerIn: parent
                width: parent.width
                visible: thread.count === 0 && parent.height > implicitHeight
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Ask about a passage or describe an edit.")
                font.pixelSize: Theme.fontBody
                wrapMode: Text.Wrap
                color: Theme.inkSoft
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: controller.ask.length > 0
            Label { text: qsTr("Allow this action?"); font.bold: true; color: Theme.ink }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(Theme.scaled(120), askText.implicitHeight)
                clip: true
                TextArea {
                    id: askText
                    text: controller.ask
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    readOnly: true
                    Accessible.name: text
                }
            }
            Flow {
                Layout.fillWidth: true
                Button { text: qsTr("Deny"); onClicked: controller.answer(false, false) }
                Button { text: qsTr("Allow once"); onClicked: controller.answer(true, false) }
                Button { text: qsTr("Always in this chat"); visible: controller.repeatable; onClicked: controller.answer(true, true) }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Label { text: qsTr("Current place"); color: Theme.inkSoft; Layout.fillWidth: true }
            IconButton { iconPath: Icons.undo; tip: qsTr("Undo turn"); enabled: pane.canUndo; onClicked: controller.undo() }
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Theme.scaled(120), Math.max(Theme.scaled(64), input.implicitHeight))
            TextArea {
                id: input
                objectName: "chatInput"
                placeholderText: qsTr("Ask about the score")
                Accessible.name: placeholderText
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.PlainText
                Keys.onReturnPressed: event => {
                    if (event.modifiers & Qt.ShiftModifier)
                        event.accepted = false;
                    else
                        pane.run("chat.send");
                }
            }
        }
        Button {
            objectName: "chatSend"
            Layout.fillWidth: true
            highlighted: true
            enabled: pane.canStop || pane.canSend
            text: pane.canStop ? qsTr("Stop") : qsTr("Send")
            onClicked: pane.run(pane.canStop ? "chat.stop" : "chat.send")
        }
    }
}
