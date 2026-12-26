// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets of the open effect, or of whole chains (ADR-0413, section 7;
// ADR-0457): Ghostnote's first, then the player's, found by words. Moving
// through the list is heard at once without an undo step, as a dragged knob
// is; choosing one is one undo step; leaving without choosing gives the
// song's sound back. Save writes over the player's preset chosen last, Save
// as names a new one with its tags.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root

    /// The editor of the open effect: its presets. Null for a chain's.
    property EffectEditor editor: null
    /// The editor of a chain: the presets of whole chains, when `editor` is null.
    property EffectChainEditor chainEditor: null
    readonly property bool chainMode: editor === null
    /// The rows the list shows (EffectEditor.presetList()).
    property var rows: []
    /// The row heard last, -1 for none, and whether one was chosen.
    property int heard: -1
    property bool chosen: false
    property bool saving: false
    /// Why saving or deleting failed, shown until the next try.
    property string failure

    function refresh() {
        heard = -1;
        rows = chainMode ? (chainEditor ? chainEditor.chainPresetList(search.text) : [])
                         : editor.presetList(search.text);
        list.currentIndex = -1;
        list.positionViewAtBeginning();
    }
    function hear(index: int) {
        if (index < 0 || index >= rows.length)
            return;
        heard = index;
        if (chainMode)
            chainEditor.previewChainPreset(rows[index].row);
        else
            editor.previewPreset(rows[index].row);
    }
    function choose(index: int) {
        if (index < 0 || index >= rows.length || !rows[index].usable)
            return;
        chosen = true;
        if (chainMode)
            chainEditor.chooseChainPreset(rows[index].row);
        else
            editor.choosePreset(rows[index].row);
        close();
    }
    // A preset's file cannot be had back once deleted or written over: both
    // are asked first.
    function remove(index: int) {
        if (index < 0 || index >= rows.length)
            return;
        confirm(false, rows[index].title, rows[index].row);
    }
    function removeNow(row: int) {
        const removed = chainMode ? chainEditor.removeChainPreset(row) : editor.removePreset(row);
        if (removed)
            refresh();
        search.forceActiveFocus();
    }
    function saveAs() {
        const name = nameField.text.trim();
        if (chainMode ? chainEditor.hasChainPreset(name) : editor.hasPreset(name))
            confirm(true, name, -1);
        else
            saveNow();
    }
    function confirm(replacing: bool, name: string, row: int) {
        askLoader.active = true;
        const dialog = askLoader.item;
        dialog.replacing = replacing;
        dialog.presetName = name;
        dialog.row = row;
        dialog.open();
    }
    function saveNow() {
        failure = "";
        const saved = chainMode ? chainEditor.saveChainPresetAs(nameField.text, tagsField.text)
                                : editor.savePresetAs(nameField.text, tagsField.text);
        if (saved) {
            stopSaving();
            refresh();
        } else {
            nameField.forceActiveFocus();
        }
    }
    // The fields go: the keyboard goes back to the search, over the list.
    function stopSaving() {
        saving = false;
        search.forceActiveFocus();
    }

    objectName: "effectPresetPopup"
    width: Theme.scaled(320)
    margins: 6
    padding: 8
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onOpened: {
        chosen = false;
        failure = "";
        saving = false;
        search.text = "";
        refresh();
        search.forceActiveFocus();
    }
    onClosed: {
        if (!chosen) {
            if (chainMode)
                chainEditor?.endChainPresetPreview();
            else
                editor?.endPresetPreview();
        }
        rows = [];
    }

    Connections {
        target: root.chainMode ? root.chainEditor : root.editor

        function onPresetFailed(message: string) {
            root.failure = message;
        }
    }

    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface
        border.width: 1
        border.color: Theme.line
    }

    contentItem: Column {
        spacing: 6

        Field {
            id: search

            objectName: "presetSearch"
            visible: !root.saving
            width: parent.width
            placeholderText: root.chainMode ? qsTr("Find a chain preset") : qsTr("Find a preset")
            Accessible.name: placeholderText
            onTextChanged: if (root.opened) root.refresh()
            Keys.onDownPressed: {
                list.forceActiveFocus();
                list.currentIndex = 0;
            }
            Keys.onReturnPressed: root.choose(list.currentIndex >= 0 ? list.currentIndex : 0)
        }

        Loader {
            id: askLoader

            active: false
            sourceComponent: AppDialog {
                id: ask

                property bool replacing: false
                property string presetName
                property int row: -1

                objectName: "presetAskDialog"
                parent: Overlay.overlay
                anchors.centerIn: parent
                // A fixed width: the buttons and the words would size each other.
                width: Theme.scaled(308) + leftPadding + rightPadding
                title: replacing ? qsTr("Replace preset") : qsTr("Delete preset")
                standardButtons: Dialog.Ok | Dialog.Cancel
                onAccepted: replacing ? root.saveNow() : root.removeNow(row)
                onAboutToShow: {
                    const ok = standardButton(Dialog.Ok);
                    if (ok)
                        ok.text = replacing ? qsTr("Replace") : qsTr("Delete");
                }

                contentItem: Column {
                    spacing: 10
                    PreviewCard {
                        width: ask.availableWidth
                        title: ask.presetName
                        icon: ask.replacing ? Icons.save : Icons.trash
                        tint: Theme.dangerInk
                    }
                    PlainLabel {
                        width: ask.availableWidth
                        wrapMode: Text.Wrap
                        text: ask.replacing
                              ? qsTr("You already have a preset of that name. Its file is written over. This cannot be undone.")
                              : qsTr("Its file is deleted from your presets folder. This cannot be undone.")
                        font.pixelSize: Theme.fontBody
                        color: Theme.ink
                    }
                }
            }
        }

        PreviewCard {
            readonly property var preset: root.rows[root.heard]
            readonly property string origin: root.editor?.openPreset || root.editor?.openName
                                             || qsTr("Chain presets")

            objectName: "presetPreview"
            // Keep each row under the pointer when the next preset has tags.
            height: Theme.scaled(54)
            width: parent.width
            visible: root.rows.length > 0 || root.saving
            title: root.saving ? nameField.text.trim() || qsTr("Name of the preset")
                   : preset?.title ?? origin
            detail: root.saving ? tagsField.text.trim() || origin
                    : preset ? preset.problem || preset.tags || (title !== origin ? origin : "") : ""
            icon: root.saving ? Icons.save : preset?.usable && (!root.chainMode || preset.fits)
                  ? Icons.sound : Icons.tuning
            tint: preset?.problem && !root.saving ? Theme.dangerInk : Theme.accentInk
        }

        ListView {
            id: list

            objectName: "presetList"
            visible: !root.saving
            width: parent.width
            height: Math.min(contentHeight, 270, Math.max(75, (root.parent ? root.parent.Window.height : 700) - 275))
            clip: true
            model: FoundRows { rows: root.rows }
            reuseItems: true
            keyNavigationEnabled: true
            boundsBehavior: Flickable.StopAtBounds
            currentIndex: -1
            Accessible.role: Accessible.List
            Accessible.name: root.chainMode ? qsTr("Chain presets") : qsTr("Presets")
            onCurrentIndexChanged: root.hear(currentIndex)
            Keys.onReturnPressed: root.choose(currentIndex)
            Keys.onEnterPressed: root.choose(currentIndex)
            ScrollBar.vertical: Scroll {}

            delegate: AbstractButton {
                id: row

                required property var modelData
                required property int index
                // The first of the player's presets says whose they are.
                readonly property bool firstMine: modelData.mine
                                                  && !root.rows[index - 1]?.mine

                width: ListView.view.width
                height: (firstMine ? 22 : 0) + 30
                hoverEnabled: true
                focusPolicy: Qt.NoFocus
                enabled: modelData.usable || modelData.mine
                text: modelData.title
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.tags.length > 0 ? qsTr("%1, %2").arg(modelData.title)
                                                                            .arg(modelData.tags)
                                                           : modelData.title
                onHoveredChanged: if (hovered) ListView.view.currentIndex = index
                onClicked: root.choose(index)

                PlainLabel {
                    visible: row.firstMine
                    x: 6
                    y: 4
                    text: qsTr("Yours")
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.inkSoft
                }
                background: Rectangle {
                    y: row.firstMine ? 22 : 0
                    height: 30
                    radius: Theme.radiusSmall
                    color: row.ListView.isCurrentItem ? Theme.hover : "transparent"
                }
                contentItem: Item {
                    PlainLabel {
                        x: 8
                        y: (row.firstMine ? 22 : 0) + (30 - height) / 2
                        width: parent.width - x - (removeButton.visible ? removeButton.width + 4 : 8)
                               - (tags.visible ? tags.width + 8 : 0)
                        text: row.modelData.title
                        elide: Text.ElideRight
                        color: row.modelData.usable ? Theme.ink : Theme.inkSoft
                    }
                    PlainLabel {
                        id: tags

                        visible: row.modelData.tags.length > 0 || row.modelData.problem.length > 0
                        anchors.right: removeButton.visible ? removeButton.left : parent.right
                        anchors.rightMargin: 6
                        y: (row.firstMine ? 22 : 0) + (30 - height) / 2
                        width: Math.min(implicitWidth, 120)
                        elide: Text.ElideRight
                        text: row.modelData.problem.length > 0 ? row.modelData.problem
                                                               : row.modelData.tags
                        font.pixelSize: Theme.fontSmall
                        color: row.modelData.problem.length > 0 ? Theme.dangerInk : Theme.inkSoft
                    }
                    IconButton {
                        id: removeButton

                        visible: row.modelData.mine
                        anchors.right: parent.right
                        y: (row.firstMine ? 22 : 0) + (30 - height) / 2
                        iconPath: Icons.trash
                        tip: qsTr("Delete %1").arg(row.modelData.title)
                        onClicked: root.remove(row.index)
                    }
                }
            }
        }

        PlainLabel {
            objectName: "presetNoneFound"
            visible: !root.saving && root.rows.length === 0
            width: parent.width
            wrapMode: Text.Wrap
            text: search.text.length > 0 ? qsTr("No preset has those words.")
                                         : qsTr("No preset yet.")
            color: Theme.inkSoft
        }
        // A chain preset of other effects is heard once chosen.
        PlainLabel {
            objectName: "presetHeardOnceChosen"
            visible: !root.saving && root.chainMode && root.heard >= 0 && root.heard < root.rows.length
                     && !root.rows[root.heard].fits
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("Its effects differ from the chain's: heard once chosen.")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }

        PlainLabel {
            objectName: "presetFailure"
            visible: root.failure.length > 0
            width: parent.width
            wrapMode: Text.Wrap
            text: root.failure
            font.pixelSize: Theme.fontSmall
            color: Theme.dangerInk
        }

        Flow {
            visible: !root.saving
            width: parent.width
            spacing: 6

            TextButton {
                objectName: "presetSave"
                visible: root.editor?.openPresetMine ?? false
                text: qsTr("Save")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("Write these values over %1").arg(root.editor?.openPreset ?? "")
                onClicked: {
                    if (root.editor.savePreset())
                        root.close();
                }
            }
            TextButton {
                objectName: "presetSaveAs"
                text: qsTr("Save as…")
                onClicked: {
                    nameField.text = root.chainMode ? "" : (root.editor.openPreset ?? "");
                    tagsField.text = "";
                    root.saving = true;
                    nameField.forceActiveFocus();
                    nameField.selectAll();
                }
            }
        }

        // The player's own default for the kind (a chain's effects and a rig's
        // blocks): one of it is made from these values, and Reset goes back to them.
        // Each on a line of its own where the two do not fit one.
        Flow {
            visible: !root.saving && !root.chainMode && (root.editor?.defaultsOffered ?? false)
            width: parent.width
            spacing: 6

            TextButton {
                objectName: "presetMakeDefault"
                text: qsTr("Make it my default")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("New ones of this kind start from these values, and Reset goes back to them")
                onClicked: {
                    if (root.editor.saveDefault())
                        root.refresh();
                }
            }
            TextButton {
                objectName: "presetForgetDefault"
                visible: root.editor?.openHasDefault ?? false
                text: qsTr("Forget my default")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("New ones of this kind start from the usual values again, and so does Reset")
                onClicked: {
                    if (root.editor.clearDefault())
                        root.refresh();
                }
            }
        }

        Column {
            visible: root.saving
            width: parent.width
            spacing: 6

            Field {
                id: nameField

                objectName: "presetName"
                width: Math.min(parent.width, Theme.scaled(220))
                placeholderText: qsTr("Name of the preset")
                Accessible.name: placeholderText
                onAccepted: root.saveAs()
            }
            Field {
                id: tagsField

                objectName: "presetTags"
                width: Math.min(parent.width, Theme.scaled(258))
                placeholderText: qsTr("Tags, separated by commas")
                Accessible.name: placeholderText
                onAccepted: root.saveAs()
            }
            Row {
                spacing: 6

                TextButton {
                    text: qsTr("Cancel")
                    onClicked: root.stopSaving()
                }
                TextButton {
                    objectName: "presetSaveConfirm"
                    kind: "main"
                    text: qsTr("Save")
                    enabled: nameField.text.trim().length > 0
                    onClicked: root.saveAs()
                }
            }
        }
    }
}
