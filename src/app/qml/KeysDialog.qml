// SPDX-License-Identifier: AGPL-3.0-or-later
// The keys of every command (ADR-0202): the menus' commands, each with its
// keys. A key is taken away with its cross and another given by pressing it;
// a key another command has is named with that command before it moves, and
// the keys by default come back for one command or for all.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App
import "SearchText.js" as SearchText

AppDialog {
    id: root

    /// The menus: an AppMenuBar, whose items that name a command are listed.
    property var menus
    /// Words a command's name or menu must hold to be listed.
    property string filter
    /// The command the next keys pressed go to, else empty.
    property string catching
    /// The keys pressed for it (portable text), else empty.
    property string caught
    /// Why the keys pressed cannot be given, else empty.
    readonly property string refusal: caught.length > 0 ? KeyMap.refusal(caught) : ""
    /// The other command that has the keys pressed, else empty: they move
    /// only once the player says so.
    readonly property string clash: {
        // Its keys are read as a condition: the compiler drops a line that
        // only names them, and what follows is then never read again.
        if (!KeyMap.labels || caught.length === 0 || refusal.length > 0)
            return "";
        const owner = KeyMap.owner(caught);
        return owner === catching ? "" : owner;
    }
    /// Every command of the menus, while the dialog shows: {command, group,
    /// name}, under its menu, a submenu's named after it.
    readonly property var commands: {
        const found = [];
        if (!visible || !menus)
            return found;
        const gather = (menu, group, prefix) => {
            for (let at = 0; at < menu.count; ++at) {
                const item = menu.itemAt(at);
                if (item && item.subMenu)
                    gather(item.subMenu, group, prefix + item.subMenu.title.replace("&", "") + " › ");
                else if (item && (item.command ?? "").length > 0)
                    found.push({ command: item.command, group: group, name: prefix + item.text });
            }
        };
        for (let at = 0; at < menus.count; ++at) {
            const menu = menus.menuAt(at);
            if (menu)
                gather(menu, menu.title.replace("&", ""), "");
        }
        return found;
    }
    /// The commands listed: those whose name or menu holds the words found.
    readonly property var rows: {
        const words = SearchText.plain(filter);
        return words.length === 0
               ? commands
               : commands.filter(row => SearchText.plain(row.name).includes(words)
                                 || SearchText.plain(row.group).includes(words)
                                 || SearchText.plain(KeyMap.labels[row.command] ?? "").includes(words));
    }

    /// The name of `command` as its menu shows it.
    function nameOf(command: string): string {
        const row = commands.find(one => one.command === command);
        return row ? row.name : command;
    }

    /// Starts listening for the keys of `command`.
    function catchKeys(command: string) {
        caught = "";
        catching = command;
        catcher.forceActiveFocus();
    }

    /// Stops listening, giving nothing.
    function stopCatching() {
        // The button that moves them goes with this.
        if (giveButton.activeFocus)
            catcher.forceActiveFocus();
        caught = "";
        catching = "";
    }

    /// Gives the keys pressed to the command listening, taking them from the
    /// command that had them.
    function give() {
        if (catching.length > 0 && caught.length > 0 && refusal.length === 0)
            KeyMap.addKey(catching, caught);
        stopCatching();
    }

    objectName: "keysDialog"
    title: qsTr("Keys")
    focus: true
    width: Math.min(640, (parent ? parent.width : 640) - 48)
    standardButtons: Dialog.Close
    // While it listens, Escape stops it instead of closing the dialog.
    closePolicy: catching.length > 0 ? Popup.NoAutoClose : Popup.CloseOnEscape
    onOpened: {
        filter = "";
        stopCatching();
        findField.forceActiveFocus();
    }
    onClosed: stopCatching()

    ColumnLayout {
        width: root.availableWidth
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                text: qsTr("Default set")
                color: Theme.ink
            }
            PopupComboBox {
                id: presetPicker

                objectName: "keysPresetPicker"
                popupWidthLimit: Theme.scaled(160)
                Accessible.name: qsTr("Default set")
                readonly property var presetIds: KeyMap.presets()
                model: presetIds.map(id => KeyMap.presetLabel(id))
                currentIndex: Math.max(0, presetIds.indexOf(KeyMap.preset))
                onActivated: index => {
                    root.stopCatching();
                    KeyMap.preset = presetIds[index];
                }
            }
            Item {
                Layout.fillWidth: true
            }
            TextButton {
                id: restoreAll
                objectName: "keysRestoreAll"
                text: qsTr("Restore all")
                enabled: KeyMap.labels ? KeyMap.anyChosen() : false
                onClicked: {
                    root.stopCatching();
                    KeyMap.restoreAll();
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Field {
                id: findField

                objectName: "keysFind"
                Layout.fillWidth: true
                Layout.maximumWidth: Theme.scaled(264)
                Layout.minimumWidth: 0
                Accessible.name: qsTr("Find a command")
                placeholderText: qsTr("Find a command or shortcut")
                text: root.filter
                onTextEdited: root.filter = text
                // What is typed here is no longer for the command listening.
                onActiveFocusChanged: {
                    if (activeFocus)
                        root.stopCatching();
                }
            }
            PlainLabel {
                objectName: "keysPreview"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                readonly property bool reset: restoreAll.enabled && (restoreAll.hovered || restoreAll.visualFocus)
                readonly property bool switching: presetPicker.popup.visible && presetPicker.highlightedIndex >= 0
                text: reset ? qsTr("Restore %1 defaults").arg(presetPicker.currentText)
                    : switching ? presetPicker.currentText + " → " + presetPicker.textAt(presetPicker.highlightedIndex)
                    : root.rows.length ? qsTr("%1 of %2 commands").arg(root.rows.length).arg(root.commands.length)
                    : qsTr("No matching commands")
                font.pixelSize: Theme.fontSmall
                color: reset || switching ? Theme.accentInk : Theme.inkSoft
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
            }
        }

        ListView {
            id: list

            objectName: "keysList"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(400, (root.parent ? root.parent.height : 600) - 290)
            clip: true
            model: FoundRows {
                key: "command"
                rows: root.rows
                onPlacesChanged: list.positionViewAtBeginning()
            }
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}
            section.property: "group"
            section.delegate: Label {
                required property string section

                width: ListView.view.width
                topPadding: 10
                bottomPadding: 4
                text: section
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.inkSoft
            }

            delegate: Rectangle {
                id: row

                required property var modelData

                readonly property string command: modelData.command
                readonly property bool listening: root.catching === command
                readonly property var keys: KeyMap.labels ? KeyMap.keys(command) : []
                readonly property bool chosen: KeyMap.labels ? !KeyMap.isDefault(command) : false

                width: ListView.view.width - 12
                height: Theme.control + 6
                radius: Theme.radiusSmall
                color: listening ? Theme.accentWash : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 4
                    spacing: 6

                    PlainLabel {
                        Layout.fillWidth: true
                        text: row.modelData.name
                        elide: Text.ElideRight
                        color: Theme.ink
                    }
                    Repeater {
                        model: row.keys

                        delegate: Rectangle {
                            id: key

                            required property string modelData

                            implicitWidth: keyRow.implicitWidth + 6
                            implicitHeight: 24
                            radius: Theme.radiusSmall
                            color: removeKey.hovered || removeKey.visualFocus ? Theme.dangerSurface : Theme.hover

                            RowLayout {
                                id: keyRow

                                anchors.verticalCenter: parent.verticalCenter
                                x: 8
                                spacing: 0

                                Label {
                                    text: KeyMap.label(key.modelData)
                                    font.pixelSize: Theme.fontSmall
                                    font.strikeout: removeKey.hovered || removeKey.visualFocus
                                    color: font.strikeout ? Theme.dangerInk : Theme.ink
                                }
                                IconButton {
                                    id: removeKey
                                    implicitWidth: 22
                                    implicitHeight: 22
                                    padding: 4
                                    iconPath: Icons.close
                                    tip: qsTr("Take %1 from it").arg(KeyMap.label(key.modelData))
                                    onClicked: {
                                        root.stopCatching();
                                        KeyMap.removeKey(row.command, key.modelData);
                                    }
                                }
                            }
                        }
                    }
                    TextButton {
                        text: row.listening ? qsTr("Cancel") : qsTr("Add keys")
                        onClicked: row.listening ? root.stopCatching() : root.catchKeys(row.command)
                    }
                    TextButton {
                        visible: row.chosen
                        text: qsTr("Restore")
                        onClicked: {
                            root.stopCatching();
                            KeyMap.restore(row.command);
                        }
                    }
                }
            }
        }

        // What the keys pressed would do, while it listens.
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Theme.control
            visible: root.catching.length > 0
            spacing: 8

            Label {
                objectName: "keysMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: root.refusal.length > 0
                      ? root.refusal
                      : root.clash.length > 0
                        ? qsTr("%1 moves from “%2” to “%3”.")
                          .arg(KeyMap.label(root.caught)).arg(root.nameOf(root.clash))
                          .arg(root.nameOf(root.catching))
                        : qsTr("Press keys for “%1” · Esc to cancel")
                          .arg(root.nameOf(root.catching))
                color: root.refusal.length > 0 ? Theme.dangerInk : Theme.ink
            }
            TextButton {
                id: giveButton

                objectName: "keysGive"
                visible: root.clash.length > 0
                kind: "main"
                text: qsTr("Reassign")
                onClicked: root.give()
                Keys.onEscapePressed: root.stopCatching()
            }
        }

        // Takes the keys pressed while it listens, before any shortcut.
        Item {
            id: catcher

            objectName: "keysCatcher"
            implicitWidth: 0
            implicitHeight: 0
            Keys.onShortcutOverride: event => event.accepted = root.catching.length > 0
            Keys.onPressed: event => {
                if (root.catching.length === 0)
                    return;
                event.accepted = true;
                if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) {
                    root.stopCatching();
                    return;
                }
                // With the keys another command has named, Tab goes to the
                // button that moves them and Enter presses it: neither is
                // taken as the keys wanted.
                if (root.clash.length > 0) {
                    if (event.key === Qt.Key_Tab && event.modifiers === Qt.NoModifier) {
                        giveButton.forceActiveFocus(Qt.TabFocusReason);
                        return;
                    }
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                            && (event.modifiers & ~Qt.KeypadModifier) === 0) {
                        root.give();
                        return;
                    }
                }
                const key = KeyMap.portable(event.key, event.modifiers);
                if (key.length === 0)
                    return; // only modifiers so far
                root.caught = key;
                if (root.refusal.length === 0 && root.clash.length === 0)
                    root.give();
            }
        }
    }
}
