// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: pane

    readonly property alias chatSession: controller
    property list<string> initialAskTools: []
    signal rulesChangedByPlayer(var tools)
    property ChatController outside: null
    property bool external: false
    property bool showOutside: false
    readonly property ChatController shown: showOutside && outside ? outside : controller
    signal externalRequested(bool enabled)
    onExternalChanged: controller.externalEnabled = external
    onOutsideChanged: showOutside = false
    required property DocumentSet songs
    required property AudioController transport
    readonly property bool canSend: !showOutside && !controller.historyOnly && !controller.busy && input.text.trim().length > 0
                                    && controller.destination.length > 0
    readonly property bool canStop: controller.busy
    readonly property bool canUndo: shown.canUndo
    signal closeRequested
    signal fileRequested(string action, string format)

    color: Theme.surface
    function compose(prompt: string) {
        showOutside = false;
        if (prompt.length)
            input.text = prompt;
        input.forceActiveFocus();
    }

    function run(command: string) {
        switch (command) {
        case "chat.new": controller.newChat(); input.clear(); break;
        case "chat.history": history.open(); break;
        case "chat.stop": controller.stop(); break;
        case "chat.undo": pane.shown.undo(); break;
        case "chat.settings": settings.open(); break;
        case "chat.context":
            controller.contextScope = (controller.contextScope + 1) % 4;
            break;
        case "chat.send":
            if (canSend && controller.send(input.text.trim()))
                input.clear();
            break;
        }
    }

    ChatController {
        id: controller
        objectName: "chatController"
        onAskToolsChanged: pane.rulesChangedByPlayer(askTools)
        onExternalChanged: {
            if (externalEnabled !== pane.external)
                pane.externalRequested(externalEnabled);
        }
        onFileRequested: (action, format) => pane.fileRequested(action, format)
    }
    Component.onCompleted: {
        controller.externalEnabled = external;
        controller.askTools = initialAskTools;
        controller.attach(songs, transport);
    }
    ChatPicker {
        id: picker
        controller: pane.chatSession
    }
    Loader {
        id: settings
        active: false
        function open() {
            if (status === Loader.Ready)
                item.open();
            else
                active = true;
        }
        sourceComponent: ChatSettings {
            parent: pane.Overlay.overlay
            anchors.centerIn: parent
            controller: pane.chatSession
            onClosed: settings.active = false
        }
        onLoaded: item.open()
    }
    AppDialog {
        id: preview
        parent: Overlay.overlay
        anchors.centerIn: parent
        title: qsTr("Context for this message")
        standardButtons: Dialog.Close
        width: Math.min(Theme.scaled(560), parent ? parent.width - 24 : Theme.scaled(560))
        height: Math.min(Theme.scaled(440), parent ? parent.height - 24 : Theme.scaled(440))
        onAboutToShow: content.text = controller.previewContext(input.text)
        onClosed: content.clear()
        contentItem: ScrollView {
            clip: true
            TextArea {
                id: content
                textFormat: TextEdit.PlainText
                readOnly: true
                wrapMode: TextEdit.WrapAnywhere
                Accessible.name: preview.title
            }
        }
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
            visible: !pane.showOutside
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
            visible: !pane.showOutside
            text: controller.historyOnly ? qsTr("This chat is read-only. Start a new chat to send a message.")
                  : controller.destination ? qsTr("Messages go to %1. The service can read this score and request edits.").arg(controller.destination)
                                         : qsTr("Choose a service before sending a message.")
        }
        Button {
            Layout.fillWidth: true
            visible: pane.external
            text: pane.showOutside ? qsTr("Return to chat") : qsTr("From outside")
            highlighted: !pane.showOutside && (pane.outside?.ask.length ?? 0) > 0
            onClicked: pane.showOutside = !pane.showOutside
        }
        ChatThread {
            id: thread
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: pane.shown.messages
            controller: pane.shown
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
            visible: pane.shown.ask.length > 0
            Label { text: qsTr("Allow this action?"); font.bold: true; color: Theme.ink }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(Theme.scaled(120), askText.implicitHeight)
                clip: true
                TextArea {
                    id: askText
                    text: pane.shown.ask
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    readOnly: true
                    Accessible.name: text
                }
            }
            Flow {
                Layout.fillWidth: true
                component Decision: Button {
                    property bool allow: false
                    property bool remember: false
                    property int number: 0
                    property ChatController target
                    onPressed: {
                        target = pane.shown;
                        number = target.requestNumber;
                    }
                    onClicked: {
                        if (target && target === pane.shown)
                            target.decide(number, allow, remember);
                    }
                }
                Decision { text: qsTr("Deny") }
                Decision { text: qsTr("Allow once"); allow: true }
                Decision { text: qsTr("Always in this chat"); visible: pane.shown.repeatable; allow: true; remember: true }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Button {
                objectName: "chatContext"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                readonly property int scope: controller.contextScope
                readonly property ScoreDocument score: pane.songs.current
                readonly property string track: score.trackNames[score.caretTrack] ?? ""
                text: scope === 0 ? qsTr("No context")
                      : scope === 1 ? qsTr("%1 · m%2").arg(track).arg(score.caretMeasure + 1)
                      : scope === 2 ? qsTr("Track · %1").arg(track) : qsTr("Whole song")
                contentItem: PlainLabel {
                    text: parent.text
                    color: Theme.ink
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
                Accessible.name: qsTr("Change context, currently %1").arg(text)
                onClicked: pane.run("chat.context")
            }
            TextButton {
                text: qsTr("Preview")
                enabled: controller.contextScope !== 0
                onClicked: preview.open()
            }
            IconButton { iconPath: Icons.undo; tip: qsTr("Undo turn"); enabled: pane.canUndo; onClicked: pane.shown.undo() }
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Theme.scaled(120), Math.max(Theme.scaled(64), input.implicitHeight))
            TextArea {
                id: input
                objectName: "chatInput"
                enabled: !pane.showOutside && !controller.historyOnly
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
        Picker {
            id: completions
            Layout.fillWidth: true
            readonly property string prefix: {
                const match = input.text.slice(0, input.cursorPosition).match(/(?:^|\s)(@[^\s]*)$/);
                return match ? match[1] : "";
            }
            visible: count > 0
            model: prefix.length > 0 && controller.contextScope > 0 ? controller.contextSuggestions(prefix) : []
            Accessible.name: qsTr("Insert a track, section or measure")
            onActivated: index => {
                const item = completions.textAt(index);
                const start = input.cursorPosition - prefix.length;
                input.remove(start, input.cursorPosition);
                input.insert(start, item + " ");
                input.cursorPosition = start + item.length + 1;
                input.forceActiveFocus();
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
