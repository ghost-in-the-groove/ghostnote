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
    AppDialog {
        id: confirmDelete
        title: qsTr("Delete all chats?")
        modal: true
        anchors.centerIn: parent
        width: Math.min(Theme.scaled(300), parent.width)
        PreviewCard {
            visible: confirmDelete.title === qsTr("Delete all chats?")
            width: confirmDelete.availableWidth
            title: qsTr("%1 chats").arg(previous.count)
            icon: Icons.trash
            tint: Theme.dangerInk
        }
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: { controller.removeHistory(-1); history.close(); }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.scaled(12)
        spacing: Theme.scaled(8)
        RowLayout {
            Layout.fillWidth: true
            Icon { path: Icons.chat; color: Theme.accentInk }
            Label {
                text: qsTr("Chat")
                font.pixelSize: Theme.fontTitle
                font.bold: true
                color: Theme.ink
                Layout.fillWidth: true
            }
            IconButton { iconPath: Icons.plus; tip: qsTr("New chat"); enabled: !controller.busy; onClicked: pane.run("chat.new") }
            IconButton { iconPath: "M3 4 V9 H8 M3.5 9 A9 9 0 1 1 4 17 M12 7 V12 L15 14"; tip: qsTr("Chat history"); enabled: !controller.busy; onClicked: history.open() }
            IconButton { iconPath: Icons.more; tip: qsTr("Chat settings"); onClicked: settings.open() }
            IconButton { iconPath: Icons.close; tip: qsTr("Close chat"); onClicked: pane.closeRequested() }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
            textFormat: Text.PlainText
            visible: !pane.showOutside && (controller.historyOnly || !thread.count)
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
            Layout.minimumHeight: 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: pane.shown.messages
            controller: pane.shown
            canRetry: !pane.showOutside && !pane.chatSession.historyOnly && !pane.chatSession.busy && !input.length
            onRetry: prompt => pane.compose(prompt)
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width - Theme.scaled(12)
                visible: thread.count === 0 && parent.height > implicitHeight && !pane.showOutside
                spacing: Theme.scaled(8)
                ChatMark {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Theme.scaled(44)
                    Layout.preferredHeight: Theme.scaled(44)
                    service: ""
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("What would you like to try?")
                    font.pixelSize: Theme.fontTitle
                    font.bold: true
                    wrapMode: Text.Wrap
                    color: Theme.ink
                }
                Repeater {
                    model: [qsTr("Add movement to the bass"), qsTr("Simplify the chorus"), qsTr("Which chords are playing here?")]
                    Button {
                        required property string modelData
                        Layout.alignment: Qt.AlignHCenter
                        Layout.maximumWidth: thread.width - Theme.scaled(16)
                        enabled: !input.length
                        text: modelData
                        onClicked: pane.compose(modelData)
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: pane.shown.ask.length > 0
            ChatProposal {
                id: comparison
                Layout.fillWidth: true
                controller: pane.shown
                transport: pane.transport
                score: pane.songs.current
                visible: available && pane.height > Theme.scaled(460)
            }
            Label { text: qsTr("Allow this action?"); font.bold: true; color: Theme.ink }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(Theme.scaled(comparison.visible ? 64 : 120), askText.implicitHeight)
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
                spacing: Theme.scaled(4)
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
                Decision { text: comparison.visible ? qsTr("Discard") : qsTr("Deny") }
                Decision { text: comparison.visible ? qsTr("Apply changes") : qsTr("Allow once"); highlighted: true; allow: true }
                Decision { text: qsTr("Always in this chat"); visible: pane.shown.repeatable; allow: true; remember: true }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            visible: !pane.showOutside && !controller.historyOnly && (!pane.shown.ask || pane.height > Theme.scaled(630))
            implicitHeight: composer.implicitHeight + Theme.scaled(16)
            radius: Theme.scaled(16)
            color: Theme.surface
            border.color: input.activeFocus ? Theme.accent : Theme.line
            ColumnLayout {
                id: composer
                anchors.fill: parent
                anchors.margins: Theme.scaled(8)
                spacing: Theme.scaled(3)
                RowLayout {
                    Layout.fillWidth: true
                    visible: controller.contextScope !== 0
                    spacing: 0
                    Button {
                        id: context
                        objectName: "chatContext"
                        Layout.maximumWidth: composer.width - Theme.tool * 2
                        Layout.minimumWidth: 0
                        readonly property int scope: controller.contextScope
                        readonly property ScoreDocument score: pane.songs.current
                        readonly property string track: score.trackNames[score.caretTrack] ?? ""
                        text: scopes[scope]
                        readonly property list<string> scopes: [qsTr("No context"),
                            qsTr("%1 · m%2").arg(track).arg(score.caretMeasure + 1),
                            qsTr("Track · %1").arg(track), qsTr("Whole song")]
                        contentItem: PlainLabel {
                            text: context.text
                            elide: Text.ElideRight
                            color: Theme.accentInk
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            color: Theme.accentWash
                            radius: Theme.radiusSmall
                            border.color: context.visualFocus ? Theme.accent : "transparent"
                        }
                        Accessible.name: qsTr("Change context, currently %1").arg(text)
                        onClicked: scopeMenu.popup()
                    }
                    IconButton { iconPath: Icons.close; tip: qsTr("No context"); onClicked: controller.contextScope = 0 }
                    IconButton { iconPath: Icons.eye; tip: qsTr("Preview"); onClicked: preview.open() }
                    Item { Layout.fillWidth: true }
                }
                AppMenu {
                    id: scopeMenu
                    previewChoices: true
                    previewIcon: Icons.chat
                    Repeater {
                        model: context.scopes
                        AppMenuItem {
                            required property int index
                            required property string modelData
                            text: modelData
                            chosen: controller.contextScope === index
                            onTriggered: controller.contextScope = index
                        }
                    }
                }
                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(Theme.scaled(120), Math.max(Theme.scaled(42), input.implicitHeight))
                    TextArea {
                        id: input
                        objectName: "chatInput"
                        enabled: !pane.showOutside && !controller.historyOnly
                        background: null
                        color: Theme.ink
                        placeholderTextColor: Theme.inkSoft
                        placeholderText: qsTr("Ask or request a change…")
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
                PopupComboBox {
                    id: completions
                    popupWidthLimit: Math.min(Theme.scaled(260), pane.width - Theme.scaled(24))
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
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)
                    IconButton { iconPath: Icons.plus; tip: qsTr("Context for this message"); onClicked: scopeMenu.popup() }
                    TextButton {
                        visible: controller.contextScope > 0
                        text: "@"
                        Accessible.name: qsTr("Insert a track, section or measure")
                        onClicked: {
                            const pos = input.cursorPosition;
                            input.insert(pos, pos && !/\s/.test(input.text[pos - 1]) ? " @" : "@");
                            input.forceActiveFocus();
                        }
                    }
                    AbstractButton {
                        id: service
                        objectName: "chatPicker"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: Theme.tool
                        enabled: !controller.busy
                        text: controller.destination || qsTr("Choose a service")
                        Accessible.name: text
                        hoverEnabled: true
                        ToolTip.visible: hovered
                        ToolTip.text: controller.destination ? qsTr("Messages go to %1. The service can read this score and request edits.").arg(controller.destination) : text
                        background: Rectangle {
                            color: service.hovered || service.visualFocus ? Theme.hover : "transparent"
                            radius: Theme.radiusSmall
                        }
                        contentItem: RowLayout {
                            ChatMark { service: controller.destination }
                            PlainLabel {
                                Layout.maximumWidth: Math.max(0, service.width - Theme.icon * 3)
                                text: service.text
                                color: Theme.ink
                                elide: Text.ElideRight
                            }
                            Icon { path: Icons.chevronDown; color: Theme.inkSoft }
                            Item { Layout.fillWidth: true }
                        }
                        onClicked: picker.open()
                    }
                    Button {
                        id: send
                        objectName: "chatSend"
                        Layout.preferredWidth: Theme.tool
                        Layout.preferredHeight: Theme.tool
                        enabled: pane.canStop || pane.canSend
                        text: pane.canStop ? qsTr("Stop") : qsTr("Send")
                        Accessible.name: text
                        ToolTip.visible: hovered
                        ToolTip.text: text
                        padding: Theme.scaled(6)
                        background: Rectangle {
                            radius: Theme.radiusSheet
                            color: Theme.accent
                            opacity: send.enabled ? 1 : 0.55
                            border.color: send.visualFocus ? Theme.ink : "transparent"
                        }
                        contentItem: Icon {
                            path: pane.canStop ? "M6 6 H18 V18 H6 Z" : "M12 20 V4 M5 11 L12 4 L19 11"
                            solid: pane.canStop
                            color: Theme.accentText
                        }
                        onClicked: pane.run(pane.canStop ? "chat.stop" : "chat.send")
                    }
                }
            }
        }
    }
}
