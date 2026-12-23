// SPDX-License-Identifier: AGPL-3.0-or-later
// Song template chooser and personal template manager (Milestone 9D, IT-11 & IT-12).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    property SongTemplateChooser chooser: defaultChooser
    /// Whether personal templates are read from and kept in the user's folder.
    property bool remember: true
    property string mode: "choose"
    property bool renaming: false
    property bool confirmingDelete: false
    property bool confirmingReplace: false
    property bool confirmingSaveOverwrite: false

    property bool includeEnsemble: true
    property bool includeScoreSetup: true
    property bool includeStructure: true
    property bool includeSound: false
    property bool includeMusic: false

    property bool replaceIncludeEnsemble: true
    property bool replaceIncludeScoreSetup: true
    property bool replaceIncludeStructure: true
    property bool replaceIncludeSound: false
    property bool replaceIncludeMusic: false

    signal templateChosen(string templateId)

    readonly property var summary: root.chooser.selectedSummary
    readonly property bool isPersonal: Boolean(root.summary && root.summary.builtIn === false)
    readonly property var savePreview: (root.chooser.hasSourceSong && root.mode === "save")
                                       ? root.chooser.previewSourceSong(
                                             root.includeEnsemble, root.includeScoreSetup,
                                             root.includeStructure, root.includeSound,
                                             root.includeMusic, saveNameField.text,
                                             saveDescriptionField.text)
                                       : ({})
    readonly property var replacePreview: (root.chooser.hasSourceSong && root.confirmingReplace)
                                          ? root.chooser.previewSourceSong(
                                                root.replaceIncludeEnsemble,
                                                root.replaceIncludeScoreSetup,
                                                root.replaceIncludeStructure,
                                                root.replaceIncludeSound,
                                                root.replaceIncludeMusic,
                                                root.summary.name ?? "",
                                                root.summary.description ?? "")
                                          : ({})

    function includedGroupsLabel(included) {
        if (!included)
            return qsTr("None");
        const groups = [];
        if (included.ensemble === true)
            groups.push(qsTr("Ensemble"));
        if (included.scoreSetup === true)
            groups.push(qsTr("Score setup"));
        if (included.structure === true)
            groups.push(qsTr("Structure"));
        if (included.sound === true)
            groups.push(qsTr("Sound"));
        if (included.music === true)
            groups.push(qsTr("Music"));
        return groups.length > 0 ? groups.join(", ") : qsTr("None");
    }

    function setMode(nextMode) {
        if (root.mode === nextMode)
            return;
        root.renaming = false;
        root.confirmingDelete = false;
        root.confirmingReplace = false;
        root.confirmingSaveOverwrite = false;
        root.chooser.clearFeedback();
        root.mode = nextMode;
        if (nextMode === "save" && root.chooser.hasSourceSong)
            saveNameField.forceActiveFocus();
    }

    function selectTemplate(templateId) {
        root.renaming = false;
        root.confirmingDelete = false;
        root.confirmingReplace = false;
        root.chooser.selectedTemplateId = templateId;
    }

    function openReplaceConfirmation() {
        root.renaming = false;
        root.confirmingDelete = false;
        root.chooser.clearFeedback();
        const inc = (root.summary && root.summary.included) ? root.summary.included : null;
        root.replaceIncludeEnsemble = inc ? (inc.ensemble !== false) : true;
        root.replaceIncludeScoreSetup = inc ? (inc.scoreSetup !== false) : true;
        root.replaceIncludeStructure = inc ? (inc.structure !== false) : true;
        root.replaceIncludeSound = inc ? (inc.sound === true) : false;
        root.replaceIncludeMusic = inc ? (inc.music === true) : false;
        root.confirmingReplace = true;
    }

    function attemptSaveFromSong(confirmOverwrite) {
        root.confirmingSaveOverwrite = false;
        const ok = root.chooser.saveSourceSong(
            saveNameField.text, root.includeEnsemble, root.includeScoreSetup,
            root.includeStructure, root.includeSound, root.includeMusic,
            saveDescriptionField.text, confirmOverwrite);
        if (ok) {
            const savedId = root.chooser.lastSavedTemplateId;
            if (savedId && savedId.length > 0)
                root.chooser.selectedTemplateId = savedId;
            root.mode = "choose";
            return true;
        }
        if (!confirmOverwrite && root.chooser.pendingReplaceId.length > 0)
            root.confirmingSaveOverwrite = true;
        return false;
    }

    function nameSaveButton() {
        const button = root.standardButton(Dialog.Apply);
        if (!button)
            return;
        button.objectName = "saveTemplateButton";
        button.text = qsTr("Save template");
        button.enabled = Qt.binding(() => root.chooser.hasSourceSong);
    }

    function selectIndex(targetIndex) {
        const items = root.chooser.templates;
        if (!items || items.length === 0)
            return;
        const clamped = Math.max(0, Math.min(items.length - 1, targetIndex));
        const target = items[clamped];
        if (!target)
            return;
        root.selectTemplate(target.id);
        templateList.currentIndex = clamped;
        templateList.positionViewAtIndex(clamped, ListView.Contain);
        if (templateList.currentItem)
            templateList.currentItem.forceActiveFocus();
    }

    objectName: "songTemplateDialog"
    title: root.mode === "save" ? qsTr("Save song as template") : qsTr("Song templates")
    // Saving has Apply, which leaves the dialog open: it may have to ask before
    // it replaces a template.
    standardButtons: root.mode === "save" ? (Dialog.Apply | Dialog.Cancel) : (Dialog.Ok | Dialog.Cancel)
    onStandardButtonsChanged: root.nameSaveButton()
    onApplied: root.attemptSaveFromSong(false)
    width: Math.min(820, parent ? parent.width - 48 : 820)
    height: Math.min(620, parent ? parent.height - 48 : 620)

    SongTemplateChooser {
        id: defaultChooser
        remember: root.remember
    }

    onAboutToShow: {
        root.nameSaveButton();
        root.renaming = false;
        root.confirmingDelete = false;
        root.confirmingReplace = false;
        root.confirmingSaveOverwrite = false;
        root.includeEnsemble = true;
        root.includeScoreSetup = true;
        root.includeStructure = true;
        root.includeSound = false;
        root.includeMusic = false;
        saveNameField.text = "";
        saveDescriptionField.text = "";
        root.chooser.clearFeedback();
    }

    // The keys go to what the dialog asks for: the list of templates, where
    // the arrows choose one, or the name to save the song under.
    onOpened: {
        if (root.mode === "save" && root.chooser.hasSourceSong)
            saveNameField.forceActiveFocus();
        else
            root.selectIndex(root.chooser.templates.findIndex(
                item => item.id === root.chooser.selectedTemplateId));
    }

    onAccepted: {
        if (root.mode === "choose")
            root.templateChosen(root.chooser.selectedTemplateId);
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        // Mode switcher when an open song is available to save as a template.
        RowLayout {
            Layout.fillWidth: true
            visible: root.chooser.hasSourceSong
            spacing: 10

            SegmentedControl {
                objectName: "templateDialogModeSwitch"
                labels: [qsTr("Templates"), qsTr("Save as template")]
                currentIndex: root.mode === "save" ? 1 : 0
                onActivated: index => root.setMode(index === 1 ? "save" : "choose")
            }

            PlainLabel {
                Layout.fillWidth: true
                visible: root.chooser.sourceSongTitle.length > 0
                text: qsTr("Open song: %1").arg(root.chooser.sourceSongTitle)
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
        }

        // File-level issues (unsupported format versions or damaged files).
        Rectangle {
            Layout.fillWidth: true
            visible: root.chooser.templateIssues.length > 0
            implicitHeight: issuesColumn.implicitHeight + 16
            radius: Theme.radiusSmall
            color: Theme.dangerSurface
            border.color: Theme.danger

            ColumnLayout {
                id: issuesColumn

                anchors.fill: parent
                anchors.margins: 8
                spacing: 4

                PlainLabel {
                    Layout.fillWidth: true
                    text: qsTr("Some personal template files could not be loaded:")
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.dangerInk
                }

                Repeater {
                    model: root.chooser.templateIssues

                    delegate: PlainLabel {
                        required property var modelData

                        Layout.fillWidth: true
                        text: qsTr("%1 (%2): %3")
                                  .arg(modelData.fileName)
                                  .arg(modelData.kind)
                                  .arg(modelData.message)
                        font.pixelSize: Theme.fontCaption
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }
                }
            }
        }

        // Feedback line for errors or status messages.
        PlainLabel {
            Layout.fillWidth: true
            visible: root.chooser.lastError.length > 0 || root.chooser.lastMessage.length > 0
            text: root.chooser.lastError.length > 0 ? root.chooser.lastError : root.chooser.lastMessage
            font.pixelSize: Theme.fontSmall
            color: root.chooser.lastError.length > 0 ? Theme.dangerInk : Theme.successInk
            wrapMode: Text.Wrap
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.mode === "choose"
            spacing: 16

            // Left column: built-in and personal templates list.
            ListView {
                id: templateList

                Layout.preferredWidth: Math.min(Theme.scaled(244), root.availableWidth * 0.39)
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: root.chooser.templates
                // A list made again, as a template is copied or renamed, starts
                // over at its first row: the keys stay on the one chosen.
                onModelChanged: {
                    const chosen = root.chooser.templates.findIndex(
                        item => item.id === root.chooser.selectedTemplateId);
                    if (chosen >= 0)
                        currentIndex = chosen;
                }

                ScrollBar.vertical: Scroll {}
                FocusFollower {
                    view: templateList
                }

                delegate: Item {
                    id: row

                    required property var modelData
                    required property int index

                    readonly property bool selected: modelData.id === root.chooser.selectedTemplateId

                    width: Math.max(0, templateList.width - 10)
                    height: 54
                    activeFocusOnTab: true
                    Accessible.role: Accessible.ListItem
                    Accessible.name: modelData.name
                    Accessible.selected: row.selected

                    HoverHandler {
                        id: rowHover
                        cursorShape: Qt.PointingHandCursor
                    }

                    TapHandler {
                        onTapped: {
                            root.selectTemplate(row.modelData.id);
                            templateList.currentIndex = row.index;
                        }
                    }

                    Keys.onUpPressed: event => {
                        root.selectIndex(row.index - 1);
                        event.accepted = true;
                    }
                    Keys.onDownPressed: event => {
                        root.selectIndex(row.index + 1);
                        event.accepted = true;
                    }
                    Keys.onSpacePressed: event => {
                        root.selectTemplate(row.modelData.id);
                        templateList.currentIndex = row.index;
                        event.accepted = true;
                    }
                    Keys.onReturnPressed: event => {
                        root.selectTemplate(row.modelData.id);
                        templateList.currentIndex = row.index;
                        event.accepted = true;
                    }
                    Keys.onEnterPressed: event => {
                        root.selectTemplate(row.modelData.id);
                        templateList.currentIndex = row.index;
                        event.accepted = true;
                    }
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Home) {
                            root.selectIndex(0);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_End) {
                            root.selectIndex(root.chooser.templates.length - 1);
                            event.accepted = true;
                        }
                    }

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radiusSmall
                        color: row.selected ? Theme.accentWash
                                            : rowHover.hovered ? Theme.hover : "transparent"
                        border.width: row.activeFocus ? 2 : row.selected ? 1 : 0
                        border.color: Theme.accentInk
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            PlainLabel {
                                Layout.fillWidth: true
                                text: row.modelData.name
                                elide: Text.ElideRight
                                font.pixelSize: Theme.fontBody
                                font.weight: row.selected ? Font.DemiBold : Font.Normal
                                color: Theme.ink
                            }

                            PlainLabel {
                                text: row.modelData.builtIn === false ? qsTr("Personal") : qsTr("Built-in")
                                font.pixelSize: Theme.fontCaption
                                color: row.modelData.builtIn === false ? Theme.accentInk : Theme.inkSoft
                            }
                        }

                        PlainLabel {
                            Layout.fillWidth: true
                            text: [qsTr("%n track(s)", "", row.modelData.trackCount),
                                   qsTr("%n measure(s)", "", row.modelData.measureCount),
                                   row.modelData.timeSignature].join(" · ")
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.line
            }

            // Right column: preview and personal template management actions.
            Flickable {
                id: details

                objectName: "songTemplateDetails"
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: detailsColumn.implicitHeight
                clip: true

                // The row that appeared last, kept in view until the player
                // scrolls: its words wrap, and it grows, after it has shown.
                property Item appeared: null

                function reveal(row: Item) {
                    appeared = row;
                    showAppeared();
                }

                function showAppeared() {
                    const row = appeared;
                    if (!row || !row.visible)
                        return;
                    detailsColumn.ensurePolished();
                    const lowest = Math.max(0, contentHeight - height);
                    contentY = Math.min(lowest, row.y, Math.max(contentY, row.y + row.height - height));
                }

                onContentHeightChanged: Qt.callLater(showAppeared)
                onHeightChanged: Qt.callLater(showAppeared)
                onMovementStarted: appeared = null

                Connections {
                    target: details.appeared

                    function onYChanged() {
                        Qt.callLater(details.showAppeared);
                    }
                    function onHeightChanged() {
                        Qt.callLater(details.showAppeared);
                    }
                }

                ScrollBar.vertical: Scroll {}
                FocusFollower {
                    view: details
                }

                ColumnLayout {
                    id: detailsColumn

                    width: Math.max(0, parent.width - 10)
                    spacing: 10

                    PlainLabel {
                        Layout.fillWidth: true
                        text: root.renaming ? renameField.text : root.summary.name ?? ""
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        visible: (root.summary.description ?? "").length > 0
                        text: root.summary.description ?? ""
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    Rectangle {
                        id: templatePreview
                        objectName: "templatePreview"

                        readonly property var parts: root.summary.sections ?? []
                        readonly property int measures: root.summary.measureCount ?? 0

                        Layout.fillWidth: true
                        implicitHeight: summaryColumn.implicitHeight + 20
                        radius: Theme.radiusCard
                        color: Theme.hover

                        ColumnLayout {
                            id: summaryColumn

                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 8

                            PlainLabel {
                                Layout.fillWidth: true
                                text: [root.summary.keySignature, root.summary.timeSignature,
                                       qsTr("%1 BPM").arg(root.summary.tempoBpm),
                                       qsTr("%n measure(s)", "", templatePreview.measures)].join("  ·  ")
                                color: Theme.accentInk
                                font.pixelSize: Theme.fontBody
                                font.weight: Font.DemiBold
                                wrapMode: Text.Wrap
                            }

                            // One strip per section, proportional to its actual length.
                            Row {
                                id: sections
                                Layout.fillWidth: true
                                spacing: 2
                                visible: templatePreview.parts.length > 0
                                clip: true

                                Repeater {
                                    model: templatePreview.parts
                                    Rectangle {
                                        required property var modelData
                                        required property int index

                                        width: Math.max(0, sections.width - (templatePreview.parts.length - 1) * 2)
                                               * modelData.measureCount / Math.max(1, templatePreview.measures)
                                        height: Theme.scaled(10)
                                        radius: 2
                                        color: Qt.alpha(Theme.accentInk, index % 2 ? 0.42 : 0.84)
                                    }
                                }
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                visible: templatePreview.parts.length > 0
                                text: qsTr("Sections: %1").arg(templatePreview.parts.map(
                                          s => s.name + " (" + s.measureCount + ")").join(", "))
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                text: (root.summary.trackNames ?? []).join(", ") || qsTr("No tracks")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        visible: Boolean(root.summary && root.summary.included)
                        text: qsTr("Includes: %1").arg(root.includedGroupsLabel(root.summary.included))
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    // Missing optional sound warnings.
                    Rectangle {
                        Layout.fillWidth: true
                        visible: root.summary.hasWarnings === true
                        implicitHeight: warningsColumn.implicitHeight + 14
                        radius: Theme.radiusSmall
                        color: Theme.bar
                        border.color: Theme.warning

                        ColumnLayout {
                            id: warningsColumn

                            anchors.fill: parent
                            anchors.margins: 7
                            spacing: 3

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Optional sound notices")
                                font.pixelSize: Theme.fontCaption
                                font.weight: Font.DemiBold
                                color: Theme.warning
                            }

                            Repeater {
                                model: root.summary.warnings ?? []

                                delegate: PlainLabel {
                                    required property string modelData

                                    Layout.fillWidth: true
                                    text: modelData
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.ink
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }

                    // Management actions.
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8

                        TextButton {
                            text: qsTr("Duplicate")
                            onClicked: {
                                root.renaming = false;
                                root.confirmingDelete = false;
                                root.confirmingReplace = false;
                                root.chooser.duplicateTemplate(root.chooser.selectedTemplateId);
                            }
                        }

                        TextButton {
                            visible: root.isPersonal
                            text: qsTr("Rename")
                            onClicked: {
                                root.confirmingDelete = false;
                                root.confirmingReplace = false;
                                renameField.text = root.summary.name ?? "";
                                root.renaming = !root.renaming;
                                if (root.renaming) {
                                    renameField.forceActiveFocus();
                                    renameField.selectAll();
                                }
                            }
                        }

                        TextButton {
                            visible: root.isPersonal && root.chooser.hasSourceSong
                            text: qsTr("Replace")
                            onClicked: {
                                if (root.confirmingReplace) {
                                    root.confirmingReplace = false;
                                } else {
                                    root.openReplaceConfirmation();
                                }
                            }
                        }

                        TextButton {
                            visible: root.isPersonal
                            kind: "danger"
                            text: qsTr("Remove")
                            onClicked: {
                                root.renaming = false;
                                root.confirmingReplace = false;
                                root.confirmingDelete = true;
                            }
                        }
                    }

                    // Inline rename prompt.
                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.isPersonal && root.renaming
                        onVisibleChanged: if (visible) Qt.callLater(details.reveal, this)
                        spacing: 8

                        Field {
                            id: renameField
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(174)
                            Accessible.name: qsTr("New template name")
                            placeholderText: qsTr("New template name")
                            onAccepted: {
                                if (root.chooser.renameTemplate(root.chooser.selectedTemplateId, text)) {
                                    root.renaming = false;
                                }
                            }
                        }

                        TextButton {
                            kind: "main"
                            text: qsTr("Save name")
                            onClicked: {
                                if (root.chooser.renameTemplate(root.chooser.selectedTemplateId,
                                                                renameField.text)) {
                                    root.renaming = false;
                                }
                            }
                        }

                        TextButton {
                            text: qsTr("Cancel")
                            onClicked: root.renaming = false
                        }
                    }

                    // Destructive replace confirmation with IT-10 inclusion choices.
                    Rectangle {
                        Layout.fillWidth: true
                        visible: root.isPersonal && root.chooser.hasSourceSong && root.confirmingReplace
                        onVisibleChanged: if (visible) Qt.callLater(details.reveal, this)
                        implicitHeight: replaceConfirmColumn.implicitHeight + 16
                        radius: Theme.radiusSmall
                        color: Theme.dangerSurface
                        border.color: Theme.danger

                        ColumnLayout {
                            id: replaceConfirmColumn

                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 8

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Replace personal template \"%1\" with the open song? Existing songs created from it will not change.")
                                          .arg(root.summary.name ?? "")
                                font.pixelSize: Theme.fontSmall
                                font.weight: Font.DemiBold
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: 6

                                Chip {
                                    objectName: "replaceEnsembleChip"
                                    text: qsTr("Ensemble")
                                    on: root.replaceIncludeEnsemble
                                    tip: qsTr("Tracks, instruments, names, strings, capo, colours and icons")
                                    onClicked: root.replaceIncludeEnsemble = !on
                                }
                                Chip {
                                    objectName: "replaceScoreSetupChip"
                                    text: qsTr("Score setup")
                                    on: root.replaceIncludeScoreSetup
                                    tip: qsTr("Key, time, initial tempo, paper, spacing and starting view hints")
                                    onClicked: root.replaceIncludeScoreSetup = !on
                                }
                                Chip {
                                    objectName: "replaceStructureChip"
                                    text: qsTr("Structure")
                                    on: root.replaceIncludeStructure
                                    tip: qsTr("Empty measures, section boundaries, meter and tempo changes")
                                    onClicked: root.replaceIncludeStructure = !on
                                }
                                Chip {
                                    objectName: "replaceSoundChip"
                                    text: qsTr("Sound")
                                    on: root.replaceIncludeSound
                                    tip: qsTr("Mix, routing, effects and portable preset values")
                                    onClicked: root.replaceIncludeSound = !on
                                }
                                Chip {
                                    objectName: "replaceMusicChip"
                                    text: qsTr("Music")
                                    on: root.replaceIncludeMusic
                                    tip: qsTr("Written notes, rests, lyrics, chord symbols and repeat signs")
                                    onClicked: root.replaceIncludeMusic = !on
                                }
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Replacement preview: Key %1 · Time %2 · %3 BPM · %4 measures · %5")
                                          .arg(root.replacePreview.keySignature ?? "C")
                                          .arg(root.replacePreview.timeSignature ?? "4/4")
                                          .arg(root.replacePreview.tempoBpm ?? 120)
                                          .arg(root.replacePreview.measureCount ?? 1)
                                          .arg((root.replacePreview.trackNames && root.replacePreview.trackNames.length > 0)
                                                   ? root.replacePreview.trackNames.join(", ")
                                                   : qsTr("No tracks"))
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                visible: root.replacePreview.hasWarnings === true
                                text: (root.replacePreview.warnings ?? []).join(" · ")
                                font.pixelSize: Theme.fontCaption
                                color: Theme.warning
                                wrapMode: Text.Wrap
                            }

                            RowLayout {
                                spacing: 8

                                TextButton {
                                    kind: "danger"
                                    text: qsTr("Confirm replace")
                                    onClicked: {
                                        if (root.chooser.replaceFromSourceSong(
                                                root.chooser.selectedTemplateId,
                                                root.replaceIncludeEnsemble,
                                                root.replaceIncludeScoreSetup,
                                                root.replaceIncludeStructure,
                                                root.replaceIncludeSound,
                                                root.replaceIncludeMusic,
                                                root.summary.description ?? "",
                                                true)) {
                                            root.confirmingReplace = false;
                                        }
                                    }
                                }

                                TextButton {
                                    text: qsTr("Cancel")
                                    onClicked: root.confirmingReplace = false
                                }
                            }
                        }
                    }

                    // Destructive delete confirmation.
                    Rectangle {
                        Layout.fillWidth: true
                        objectName: "templateRemoveConfirmation"
                        visible: root.isPersonal && root.confirmingDelete
                        onVisibleChanged: if (visible) Qt.callLater(details.reveal, this)
                        implicitHeight: deleteConfirmColumn.implicitHeight + 16
                        radius: Theme.radiusSmall
                        color: Theme.dangerSurface
                        border.color: Theme.danger

                        ColumnLayout {
                            id: deleteConfirmColumn

                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 8

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Remove personal template \"%1\"? Existing songs created from it will not change.")
                                          .arg(root.summary.name ?? "")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }

                            RowLayout {
                                spacing: 8

                                TextButton {
                                    kind: "danger"
                                    text: qsTr("Confirm remove")
                                    onClicked: {
                                        if (root.chooser.removeTemplate(root.chooser.selectedTemplateId,
                                                                        true)) {
                                            root.confirmingDelete = false;
                                        }
                                    }
                                }

                                TextButton {
                                    text: qsTr("Cancel")
                                    onClicked: root.confirmingDelete = false
                                }
                            }
                        }
                    }
                }
            }
        }

        // Save-as-template mode: IT-10 choices, name, live preview and overwrite confirmation.
        Flickable {
            id: saveView

            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.mode === "save"
            contentWidth: width
            contentHeight: saveColumn.implicitHeight
            clip: true

            // The question of replacing a template comes below the rest, and
            // the button that asks it is not in this page: bring it into view.
            function showQuestion() {
                if (root.confirmingSaveOverwrite)
                    contentY = Math.max(0, contentHeight - height);
            }

            onContentHeightChanged: Qt.callLater(showQuestion)

            ScrollBar.vertical: Scroll {}
            FocusFollower {
                view: saveView
            }

            ColumnLayout {
                id: saveColumn

                width: Math.max(0, parent.width - 10)
                spacing: 10

                PlainLabel {
                    Layout.fillWidth: true
                    visible: !root.chooser.hasSourceSong
                    text: qsTr("Open a song first to save it as a template.")
                    font.pixelSize: Theme.fontBody
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.chooser.hasSourceSong
                    spacing: 10

                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Template name")
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }

                    Field {
                        id: saveNameField

                        objectName: "saveTemplateNameField"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Template name")
                        placeholderText: qsTr("Template name")
                        onTextChanged: root.confirmingSaveOverwrite = false
                    }

                    Field {
                        id: saveDescriptionField

                        objectName: "saveTemplateDescriptionField"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Template description")
                        placeholderText: qsTr("Description (optional)")
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("What to carry from the song")
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: 6

                        Chip {
                            objectName: "includeEnsembleChip"
                            text: qsTr("Ensemble")
                            on: root.includeEnsemble
                            tip: qsTr("Tracks, instruments, names, strings, capo, colours and icons")
                            onClicked: root.includeEnsemble = !on
                        }
                        Chip {
                            objectName: "includeScoreSetupChip"
                            text: qsTr("Score setup")
                            on: root.includeScoreSetup
                            tip: qsTr("Key, time, initial tempo, paper, spacing and starting view hints")
                            onClicked: root.includeScoreSetup = !on
                        }
                        Chip {
                            objectName: "includeStructureChip"
                            text: qsTr("Structure")
                            on: root.includeStructure
                            tip: qsTr("Empty measures, section boundaries, meter and tempo changes")
                            onClicked: root.includeStructure = !on
                        }
                        Chip {
                            objectName: "includeSoundChip"
                            text: qsTr("Sound")
                            on: root.includeSound
                            tip: qsTr("Mix, routing, effects and portable preset values")
                            onClicked: root.includeSound = !on
                        }
                        Chip {
                            objectName: "includeMusicChip"
                            text: qsTr("Music")
                            on: root.includeMusic
                            tip: qsTr("Written notes, rests, lyrics, chord symbols and repeat signs")
                            onClicked: root.includeMusic = !on
                        }
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Document identity excluded: title, credits, source path, undo history and linked recordings are never saved in a template.")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    // Live preview of the extracted template.
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: savePreviewColumn.implicitHeight + 16
                        radius: Theme.radiusSmall
                        color: Theme.bar
                        border.color: Theme.line

                        ColumnLayout {
                            id: savePreviewColumn

                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 6

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Preview: %1")
                                          .arg(saveNameField.text.trim().length > 0
                                                   ? saveNameField.text.trim()
                                                   : qsTr("Untitled template"))
                                font.pixelSize: Theme.fontBody
                                font.weight: Font.DemiBold
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Key: %1 · Time: %2 · Tempo: %3 BPM · %4 measures")
                                          .arg(root.savePreview.keySignature ?? "C")
                                          .arg(root.savePreview.timeSignature ?? "4/4")
                                          .arg(root.savePreview.tempoBpm ?? 120)
                                          .arg(root.savePreview.measureCount ?? 1)
                                font.pixelSize: Theme.fontSmall
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Ensemble: %1")
                                          .arg((root.savePreview.trackNames && root.savePreview.trackNames.length > 0)
                                                   ? root.savePreview.trackNames.join(", ")
                                                   : qsTr("No tracks"))
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                visible: Boolean(root.savePreview.sections && root.savePreview.sections.length > 0)
                                text: {
                                    if (!root.savePreview.sections)
                                        return "";
                                    return qsTr("Sections: %1")
                                        .arg(root.savePreview.sections.map(s => s.name + " (" + s.measureCount + ")").join(", "));
                                }
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                            }

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Includes: %1").arg(root.includedGroupsLabel(root.savePreview.included))
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                visible: root.savePreview.hasWarnings === true
                                implicitHeight: saveWarningsColumn.implicitHeight + 12
                                radius: Theme.radiusSmall
                                color: Theme.surface
                                border.color: Theme.warning

                                ColumnLayout {
                                    id: saveWarningsColumn

                                    anchors.fill: parent
                                    anchors.margins: 6
                                    spacing: 3

                                    PlainLabel {
                                        Layout.fillWidth: true
                                        text: qsTr("Optional sound notices")
                                        font.pixelSize: Theme.fontCaption
                                        font.weight: Font.DemiBold
                                        color: Theme.warning
                                    }

                                    Repeater {
                                        model: root.savePreview.warnings ?? []

                                        delegate: PlainLabel {
                                            required property string modelData

                                            Layout.fillWidth: true
                                            text: modelData
                                            font.pixelSize: Theme.fontCaption
                                            color: Theme.ink
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Destructive name-collision overwrite confirmation.
                    Rectangle {
                        objectName: "saveOverwriteConfirmBanner"
                        Layout.fillWidth: true
                        visible: root.confirmingSaveOverwrite
                        implicitHeight: overwriteColumn.implicitHeight + 16
                        radius: Theme.radiusSmall
                        color: Theme.dangerSurface
                        border.color: Theme.danger

                        ColumnLayout {
                            id: overwriteColumn

                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 8

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("A personal template named \"%1\" already exists. Replace it? Existing songs created from it will not change.")
                                          .arg(saveNameField.text.trim())
                                font.pixelSize: Theme.fontSmall
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }

                            RowLayout {
                                spacing: 8

                                TextButton {
                                    kind: "danger"
                                    text: qsTr("Confirm replace")
                                    onClicked: root.attemptSaveFromSong(true)
                                }

                                TextButton {
                                    text: qsTr("Cancel")
                                    onClicked: root.confirmingSaveOverwrite = false
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
