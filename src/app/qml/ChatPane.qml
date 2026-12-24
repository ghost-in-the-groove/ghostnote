// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: pane

    /// Has the keyboard when what had it in the panel goes (WindowKeyboard):
    /// the message, while one can be written.
    readonly property Item keyboardRest: input.enabled ? input : pane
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
    /// Escape in the message: the keyboard goes to the score.
    signal scoreRequested
    signal fileRequested(string action, string format)

    color: Theme.surface
    function compose(prompt: string) {
        showOutside = false;
        if (prompt.length) {
            input.text = prompt;
            input.cursorPosition = input.length;
        }
        input.forceActiveFocus();
    }

    /// As it closes: the turn, the program it runs and the conversation end, and
    /// what it opened over the window goes with it.
    function leave() {
        picker.close();
        settings.item?.close();
        preview.close();
        confirmDelete.close();
        history.close();
        controller.stop();
        controller.newChat();
        showOutside = false;
        input.clear();
    }

    function run(command: string) {
        switch (command) {
        case "chat.new":
            if (!controller.busy) {
                controller.newChat();
                input.clear();
                compose("");
            }
            break;
        case "chat.history": history.open(); break;
        case "chat.stop": controller.stop(); break;
        case "chat.undo": pane.shown.undo(); break;
        case "chat.settings": settings.open(); break;
        case "chat.context":
            controller.contextScope = (controller.contextScope + 1) % 4;
            break;
        case "chat.send":
            if (canSend && controller.send(input.text.trim())) {
                input.clear();
                thread.latest();
                input.forceActiveFocus();
            }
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
        onClosed: {
            if (pane.visible)
                input.forceActiveFocus();
        }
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
            ScrollBar.vertical: Scroll {}
            TextArea {
                id: content
                textFormat: TextEdit.PlainText
                readOnly: true
                wrapMode: TextEdit.WrapAnywhere
                Accessible.name: preview.title
            }
        }
    }
    Sheet {
        id: history
        objectName: "chatHistory"
        anchors.centerIn: parent
        width: pane.width
        height: Math.min(pane.height, Theme.scaled(460))
        modal: true
        focus: true
        onOpened: previous.model = controller.history()
        contentItem: ColumnLayout {
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Chat history")
                    font.bold: true
                    color: Theme.ink
                }
                IconButton { iconPath: Icons.close; tip: qsTr("Close"); onClicked: history.close() }
            }
            ListView {
                id: previous
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                ScrollBar.vertical: Scroll {}
                Label {
                    anchors.centerIn: parent
                    visible: !previous.count
                    text: qsTr("No chats yet")
                    color: Theme.inkSoft
                }
                delegate: RowLayout {
                    required property string modelData
                    required property int index
                    width: previous.width - Theme.scaled(9)
                    ItemDelegate {
                        Layout.fillWidth: true
                        text: parent.modelData
                        contentItem: PlainLabel { text: parent.text; elide: Text.ElideRight }
                        onClicked: {
                            pane.showOutside = false;
                            controller.openHistory(parent.index);
                            history.close();
                            thread.latest();
                        }
                    }
                    IconButton {
                        iconPath: Icons.trash
                        tip: qsTr("Delete chat")
                        danger: true
                        onClicked: confirmDelete.ask(parent.index)
                    }
                }
            }
            TextButton {
                text: qsTr("Delete all chats")
                kind: "danger"
                visible: previous.count > 0
                onClicked: confirmDelete.ask(-1)
            }
        }
    }
    AppDialog {
        id: confirmDelete
        property int row: -1
        function ask(index: int) {
            row = index;
            open();
        }
        title: row < 0 ? qsTr("Delete all chats?") : qsTr("Delete this chat?")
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
        onAccepted: {
            controller.removeHistory(row);
            previous.model = controller.history();
            if (row < 0)
                history.close();
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.scaled(12)
        spacing: Theme.scaled(8)
        RowLayout {
            Layout.fillWidth: true
            PublisherLogo {
                visible: thread.count > 0 || pane.showOutside || conversation.compact
                implicitHeight: Theme.icon
                color: Theme.accentInk
                Accessible.ignored: true
            }
            Label {
                text: qsTr("Chat")
                font.pixelSize: Theme.fontTitle
                font.bold: true
                color: Theme.ink
                Layout.fillWidth: true
            }
            IconButton { iconPath: Icons.plus; tip: qsTr("New chat"); enabled: !controller.busy; onClicked: pane.run("chat.new") }
            IconButton { iconPath: "M3 4 V9 H8 M3.5 9 A9 9 0 1 1 4 17 M12 7 V12 L15 14"; tip: qsTr("Chat history"); enabled: !controller.busy; onClicked: history.open() }
            IconButton { iconPath: Icons.effectSliders; tip: qsTr("Chat settings"); onClicked: settings.open() }
            IconButton { iconPath: Icons.close; tip: qsTr("Close chat"); onClicked: pane.closeRequested() }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
        RowLayout {
            Layout.fillWidth: true
            visible: !pane.showOutside && controller.historyOnly
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
                text: qsTr("This chat is read-only.")
            }
            TextButton { text: qsTr("New chat"); iconPath: Icons.plus; onClicked: pane.run("chat.new") }
        }
        Button {
            Layout.fillWidth: true
            visible: pane.external
            text: pane.showOutside ? qsTr("Return to chat") : qsTr("From outside")
            highlighted: !pane.showOutside && (pane.outside?.ask.length ?? 0) > 0
            onClicked: pane.showOutside = !pane.showOutside
        }
        Item {
            id: conversation
            readonly property bool compact: height < Theme.scaled(260)
            Layout.minimumHeight: 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            ChatThread {
                id: thread
                objectName: "chatThread"
                anchors.fill: parent
                model: pane.shown.messages
                controller: pane.shown
                canRetry: !pane.showOutside && !controller.historyOnly && !controller.busy && !input.length
                onRetry: prompt => pane.compose(prompt)
            }
            Loader {
                anchors.fill: parent
                active: !thread.count && !pane.showOutside && !controller.historyOnly
                sourceComponent: Flickable {
                    clip: true
                    contentHeight: welcome.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: Scroll {}
                    ChatWelcome {
                        id: welcome
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.max(0, Math.min(conversation.width - Theme.scaled(16), Theme.scaled(360)))
                        y: Math.max(0, (conversation.height - implicitHeight) * 0.44)
                        drafting: input.length > 0
                        compact: conversation.compact
                        configured: service.configured
                        onSelected: prompt => pane.compose(prompt)
                    }
                }
            }
            TextButton {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.scaled(6)
                visible: !thread.following && thread.count > 0 && parent.height > height
                text: qsTr("Latest message")
                iconPath: Icons.chevronDown
                kind: "main"
                onClicked: thread.latest()
            }
        }
        PlainLabel {
            Layout.fillWidth: true
            visible: !pane.showOutside && !controller.historyOnly && !thread.count && controller.destination.length > 0
            text: service.disclosure
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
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
                ScrollBar.vertical: Scroll {}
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
                    spacing: Theme.scaled(2)
                    AbstractButton {
                        id: context
                        objectName: "chatContext"
                        Layout.fillWidth: true
                        Layout.maximumWidth: implicitWidth
                        Layout.minimumWidth: 0
                        implicitWidth: implicitContentWidth + 2 * horizontalPadding
                        implicitHeight: Theme.tool
                        horizontalPadding: Theme.scaled(8)
                        readonly property int scope: controller.contextScope
                        readonly property ScoreDocument score: pane.songs.current
                        readonly property string track: score.trackNames[score.caretTrack] ?? ""
                        text: scopes[scope]
                        readonly property list<string> scopes: [qsTr("No context"),
                            qsTr("%1 · m%2").arg(track).arg(score.caretMeasure + 1),
                            qsTr("Track · %1").arg(track), qsTr("Whole song")]
                        hoverEnabled: true
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: Accessible.name
                        contentItem: RowLayout {
                            spacing: Theme.scaled(2)
                            PlainLabel {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                tells: false
                                text: context.text
                                elide: Text.ElideMiddle
                                font.pixelSize: Theme.fontBody
                                color: Theme.accentInk
                            }
                            Icon { path: Icons.chevronDown; color: Theme.accentInk }
                        }
                        background: Rectangle {
                            color: Theme.accentWash
                            radius: Theme.radiusSmall
                            border.color: context.visualFocus ? Theme.accent : "transparent"
                        }
                        Accessible.name: qsTr("Change context, currently %1").arg(text)
                        onClicked: scopeMenu.popup()
                    }
                    IconButton {
                        visible: context.scope > 0 && composer.width >= Theme.scaled(260)
                        iconPath: Icons.close
                        tip: qsTr("Remove context")
                        onClicked: controller.contextScope = 0
                    }
                    Item { Layout.fillWidth: true }
                    IconButton {
                        visible: context.scope > 0
                        iconPath: Icons.eye
                        tip: qsTr("Preview context")
                        onClicked: preview.open()
                    }
                    TextButton {
                        visible: controller.contextScope > 0
                        text: "@"
                        Layout.preferredWidth: Theme.tool
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: Accessible.name
                        Accessible.name: qsTr("Insert a track, section or measure")
                        onClicked: {
                            const pos = input.cursorPosition;
                            input.insert(pos, pos && !/\s/.test(input.text[pos - 1]) ? " @" : "@");
                            input.forceActiveFocus();
                        }
                    }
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
                    ScrollBar.vertical: Scroll {}
                    Basic.TextArea {
                        id: input
                        objectName: "chatInput"
                        enabled: !pane.showOutside && !controller.historyOnly
                        background: null
                        font.pixelSize: Theme.scaled(14)
                        padding: Theme.scaled(8)
                        leftPadding: padding
                        color: Theme.ink
                        placeholderTextColor: Theme.inkSoft
                        placeholderText: qsTr("Ask or request a change…")
                        Accessible.name: placeholderText
                        wrapMode: TextEdit.Wrap
                        textFormat: TextEdit.PlainText
                        function submit(event) {
                            if (event.modifiers & Qt.ShiftModifier || inputMethodComposing) {
                                event.accepted = false;
                            } else if (!controller.destination && text.trim().length) {
                                picker.open();
                            } else {
                                pane.run("chat.send");
                            }
                        }
                        Keys.onReturnPressed: event => submit(event)
                        Keys.onEnterPressed: event => submit(event)
                        Keys.onEscapePressed: pane.scoreRequested()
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
                    keepsChoice: false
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
                    AbstractButton {
                        id: service
                        objectName: "chatPicker"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: Theme.tool
                        enabled: !controller.busy
                        readonly property bool configured: controller.destination.length > 0
                        horizontalPadding: Theme.scaled(8)
                        text: controller.destination || qsTr("Choose a service")
                        Accessible.name: text
                        hoverEnabled: true
                        ToolTip.visible: hovered || visualFocus
                        readonly property string disclosure: qsTr("Messages go to %1. The service can read this score and request edits.").arg(controller.destination)
                        ToolTip.text: configured ? disclosure : text
                        background: Rectangle {
                            color: service.down ? Theme.pressed : service.hovered ? Theme.hover
                                   : service.configured ? "transparent" : Theme.accentWash
                            border.color: service.visualFocus ? Theme.accentInk : "transparent"
                            radius: Theme.radiusCard
                        }
                        contentItem: RowLayout {
                            ChatMark {
                                active: service.configured
                                visible: active
                                service: controller.destination
                            }
                            PlainLabel {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                tells: false
                                text: service.text
                                color: service.configured ? Theme.ink : Theme.accentInk
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Icon { path: Icons.chevronDown; color: Theme.accentInk }
                        }
                        onClicked: picker.open()
                    }
                    AbstractButton {
                        id: send
                        objectName: "chatSend"
                        visible: service.configured || pane.canStop
                        Layout.preferredWidth: Theme.tool
                        Layout.preferredHeight: Theme.tool
                        enabled: pane.canStop || pane.canSend
                        hoverEnabled: true
                        text: pane.canStop ? qsTr("Stop") : qsTr("Send")
                        Accessible.name: text
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: pane.canStop ? text : qsTr("Enter to send · Shift+Enter for a new line")
                        padding: Theme.scaled(6)
                        background: Rectangle {
                            radius: Theme.radiusSheet
                            color: send.down ? Qt.darker(Theme.accent, 1.18)
                                             : send.hovered ? Qt.lighter(Theme.accent, 1.12) : Theme.accent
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
