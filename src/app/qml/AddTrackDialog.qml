// SPDX-License-Identifier: AGPL-3.0-or-later
// Searchable Add track dialog (IT-02, IT-03): browse the nine instrument
// families, toggle persisted favourites, recall recent choices, search by
// bilingual names and aliases, audition the selected preset, and configure
// name, sound, initial view, icon, colour and compatible tuning before adding.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document
    property AudioController playback: null
    property alias remember: choices.remember
    property alias settingsFile: choices.settingsFile
    readonly property alias instrumentChoices: choices

    signal added(int track)

    readonly property var allPresets: document ? document.instrumentPresets : []
    readonly property var families: document ? document.instrumentFamilies : []
    readonly property bool searching: searchField.text.trim().length > 0

    property string currentCategory: "all"
    property string categoryBeforeSearch: ""
    property int currentResultIndex: -1
    property string preservePresetId: ""
    property bool addPending: false
    property var previewIcons: ({})
    TrackIconPicker {
        id: instrumentIcons
        property string presetId
        onChosen: key => {
            root.previewIcons = Object.assign({}, root.previewIcons, {[presetId]: key});
            if (presetId === root.selectedPresetId)
                root.draftIcon = key.length > 0 ? key
                                                : (root.selectedEntry?.icon ?? "electric-guitar");
        }
    }

    // Per-selection configuration draft (reset to IT-01 defaults on selection).
    property string draftName: ""
    property int draftProgram: 0
    property int draftView: ScoreDocument.Both
    property string draftIcon: ""
    property color draftColour: "#4c78a8"
    property string draftTuningPreset: ""
    property string draftTuningNotes: ""
    property string draftTuningFamily: ""
    property int draftStringCount: 0
    property string draftTuningError: ""
    property int colourPaletteIndex: 0

    readonly property var sidebarCategories: {
        const list = [
            {
                id: "all",
                label: qsTr("All"),
                count: allPresets.length,
                kind: "special"
            },
            {
                id: "favourites",
                label: qsTr("Favourites"),
                count: choices.favourites.length,
                kind: "special"
            },
            {
                id: "recent",
                label: qsTr("Recent"),
                count: choices.recent.length,
                kind: "special"
            }
        ];
        for (const family of families) {
            list.push({
                id: family.id,
                label: family.name,
                count: family.presets ? family.presets.length : 0,
                kind: "family"
            });
        }
        return list;
    }

    readonly property var displayedRows: {
        if (searching) {
            const _rev = instrumentSearch.revision;
            const matches = [];
            for (let i = 0; i < instrumentSearch.count; ++i) {
                const idx = instrumentSearch.commandAt(i);
                if (idx >= 0 && idx < allPresets.length) {
                    matches.push({
                        isHeading: false,
                        headingTitle: "",
                        section: "search",
                        preset: allPresets[idx]
                    });
                }
            }
            return matches;
        }

        const rows = [];
        if (currentCategory === "all") {
            const favs = choices.favourites;
            if (favs.length > 0) {
                rows.push({
                    isHeading: true,
                    headingTitle: qsTr("Favourites"),
                    section: "favourites",
                    preset: null
                });
                for (const entry of favs) {
                    rows.push({
                        isHeading: false,
                        headingTitle: "",
                        section: "favourites",
                        preset: entry
                    });
                }
            }

            const recents = choices.recent;
            if (recents.length > 0) {
                rows.push({
                    isHeading: true,
                    headingTitle: qsTr("Recent"),
                    section: "recent",
                    preset: null
                });
                for (const entry of recents) {
                    rows.push({
                        isHeading: false,
                        headingTitle: "",
                        section: "recent",
                        preset: entry
                    });
                }
            }

            for (const family of families) {
                const presets = family.presets ?? [];
                if (presets.length === 0)
                    continue;
                rows.push({
                    isHeading: true,
                    headingTitle: family.name,
                    section: family.id,
                    preset: null
                });
                for (const entry of presets) {
                    rows.push({
                        isHeading: false,
                        headingTitle: "",
                        section: family.id,
                        preset: entry
                    });
                }
            }
            return rows;
        }

        if (currentCategory === "favourites") {
            for (const entry of choices.favourites) {
                rows.push({
                    isHeading: false,
                    headingTitle: "",
                    section: "favourites",
                    preset: entry
                });
            }
            return rows;
        }

        if (currentCategory === "recent") {
            for (const entry of choices.recent) {
                rows.push({
                    isHeading: false,
                    headingTitle: "",
                    section: "recent",
                    preset: entry
                });
            }
            return rows;
        }

        for (const family of families) {
            if (family.id === currentCategory) {
                for (const entry of (family.presets ?? [])) {
                    rows.push({
                        isHeading: false,
                        headingTitle: "",
                        section: family.id,
                        preset: entry
                    });
                }
                break;
            }
        }
        return rows;
    }

    onDisplayedRowsChanged: {
        if (preservePresetId.length > 0) {
            const kept = displayedRows.findIndex(r => !r.isHeading && r.preset.id === preservePresetId);
            preservePresetId = "";
            if (kept >= 0) {
                currentResultIndex = kept;
                return;
            }
        }
        selectFirstInstrument();
    }

    readonly property var selectedEntry: {
        if (currentResultIndex < 0 || currentResultIndex >= displayedRows.length)
            return null;
        const row = displayedRows[currentResultIndex];
        return row && !row.isHeading ? row.preset : null;
    }
    readonly property string selectedPresetId: selectedEntry ? (selectedEntry.id ?? "") : ""
    readonly property bool isPercussion: selectedEntry ? (selectedEntry.kind === "percussion") : false
    readonly property bool isFretted: selectedEntry ? (selectedEntry.fretted === true) : false
    readonly property bool isAuditioning: playback ? playback.instrumentAuditioning : false

    readonly property var gmSoundList: {
        if (!document)
            return [];
        const list = [];
        for (const family of document.generalMidiSounds) {
            const famName = family.name ?? "";
            for (const item of (family.programs ?? [])) {
                list.push({
                    program: item.program,
                    name: item.name,
                    family: famName,
                    label: item.name
                });
            }
        }
        return list;
    }
    readonly property var iconLibrary: document ? document.instrumentIcons : []
    readonly property var iconPaths: iconLibrary.map(item => Icons.instrument(item.id))

    readonly property var soundStatus: {
        if (!selectedEntry || !playback)
            return ({
                        missing: false,
                        usingBuiltin: false,
                        loading: false,
                        sourceName: "",
                        resolvedSound: "",
                        message: "",
                        deviceError: ""
                    });
        return soundStatusWith([playback.soundFont, playback.guitarSfz, playback.bassSfz,
                                playback.loadingSoundFont, playback.errorMessage]);
    }
    // Asked again when any of the `banks` or their state changes.
    function soundStatusWith(banks) {
        return playback.instrumentSoundStatus(selectedEntry.kind ?? "", draftProgram);
    }
    readonly property string soundNoticeText: {
        const msg = soundStatus.message ?? "";
        const err = soundStatus.deviceError ?? "";
        if (msg.length > 0 && err.length > 0)
            return msg + "\n" + err;
        return msg.length > 0 ? msg : err;
    }

    onSelectedEntryChanged: applyPresetDefaults(selectedEntry)

    function rebuildSearchIndex() {
        instrumentSearch.setCommands(allPresets.map(entry => ({
            id: entry.id,
            name: entry.name,
            group: entry.familyName ?? "",
            words: [
                entry.keywords ?? "",
                (entry.aliases ?? []).join(" "),
                entry.soundName ?? "",
                entry.tuningNotes ?? ""
            ].join(" "),
            enabled: true
        })));
    }

    function firstInstrumentRow(): int {
        for (let i = 0; i < displayedRows.length; ++i) {
            if (!displayedRows[i].isHeading)
                return i;
        }
        return -1;
    }

    function lastInstrumentRow(): int {
        for (let i = displayedRows.length - 1; i >= 0; --i) {
            if (!displayedRows[i].isHeading)
                return i;
        }
        return -1;
    }

    function selectFirstInstrument() {
        currentResultIndex = firstInstrumentRow();
        if (resultList.count > 0)
            resultList.positionViewAtBeginning();
    }

    function selectRow(row: int) {
        if (row >= 0 && row < displayedRows.length && !displayedRows[row].isHeading)
            currentResultIndex = row;
    }

    function ensureRowVisible(row: int) {
        if (row < 0 || row >= displayedRows.length)
            return;
        if (row > 0 && displayedRows[row - 1].isHeading)
            resultList.positionViewAtIndex(row - 1, ListView.Contain);
        resultList.positionViewAtIndex(row, ListView.Contain);
    }

    function moveSelection(delta: int, focusDelegate: bool) {
        const count = displayedRows.length;
        if (count === 0 || delta === 0)
            return;
        let at = currentResultIndex;
        if (at < 0 || at >= count || displayedRows[at].isHeading)
            at = delta > 0 ? -1 : count;
        let remaining = Math.abs(delta);
        const step = delta > 0 ? 1 : -1;
        while (remaining > 0) {
            let next = at + step;
            while (next >= 0 && next < count && displayedRows[next].isHeading)
                next += step;
            if (next < 0 || next >= count)
                break;
            at = next;
            --remaining;
        }
        if (at >= 0 && at < count && !displayedRows[at].isHeading) {
            currentResultIndex = at;
            ensureRowVisible(at);
            if (focusDelegate) {
                const item = resultList.itemAtIndex(at);
                if (item)
                    item.forceActiveFocus(Qt.TabFocusReason);
            }
        }
    }

    function jumpSelection(toEnd: bool, focusDelegate: bool) {
        const target = toEnd ? lastInstrumentRow() : firstInstrumentRow();
        if (target < 0)
            return;
        currentResultIndex = target;
        ensureRowVisible(target);
        if (focusDelegate) {
            const item = resultList.itemAtIndex(target);
            if (item)
                item.forceActiveFocus(Qt.TabFocusReason);
        }
    }

    function selectCategory(categoryId: string) {
        if (searching) {
            categoryBeforeSearch = "";
            searchField.clear();
        }
        currentCategory = categoryId;
        selectFirstInstrument();
    }

    function moveCategory(delta: int) {
        const idx = sidebarCategories.findIndex(c => c.id === currentCategory);
        const base = idx < 0 ? 0 : idx;
        const next = Math.max(0, Math.min(sidebarCategories.length - 1, base + delta));
        if (next === base)
            return;
        selectCategory(sidebarCategories[next].id);
        const item = categoryList.itemAtIndex(next);
        if (item)
            item.forceActiveFocus(Qt.TabFocusReason);
    }

    function handleSearchTextChanged() {
        const active = searchField.text.trim().length > 0;
        if (active) {
            if (categoryBeforeSearch.length === 0)
                categoryBeforeSearch = currentCategory;
            instrumentSearch.find(searchField.text);
        } else if (categoryBeforeSearch.length > 0) {
            currentCategory = categoryBeforeSearch;
            categoryBeforeSearch = "";
        }
        selectFirstInstrument();
    }

    function clearSearch() {
        if (searchField.text.length > 0)
            searchField.clear();
    }

    function clearSearchAndFocus() {
        clearSearch();
        searchField.forceActiveFocus();
    }

    function isFavourite(presetId: string): bool {
        return choices.favouriteIds.includes(presetId);
    }

    function toggleFavourite(presetId: string) {
        if (!presetId || presetId.length === 0)
            return;
        preservePresetId = selectedPresetId;
        choices.toggleFavourite(presetId);
        if (preservePresetId.length > 0) {
            const sameRow = displayedRows.findIndex(r => !r.isHeading && r.preset.id === preservePresetId);
            preservePresetId = "";
            if (sameRow >= 0) {
                currentResultIndex = sameRow;
                return;
            }
            selectFirstInstrument();
        }
    }

    function stopAudition() {
        if (playback)
            playback.stopInstrumentAudition();
    }

    function toggleAudition() {
        if (!selectedEntry || !playback)
            return;
        if (playback.instrumentAuditioning) {
            stopAudition();
        } else {
            playback.auditionInstrument(selectedEntry.kind ?? "", draftProgram, draftTuningNotes);
        }
    }

    function applyPresetDefaults(entry) {
        stopAudition();
        if (!entry) {
            draftName = "";
            draftProgram = 0;
            draftView = ScoreDocument.Standard;
            draftIcon = "";
            draftColour = document ? document.nextTrackColour() : "#4c78a8";
            draftTuningPreset = "";
            draftTuningNotes = "";
            draftTuningFamily = "";
            draftStringCount = 0;
            draftTuningError = "";
            return;
        }
        draftName = entry.name ?? "";
        draftProgram = entry.midiProgram ?? 0;
        draftView = entry.fretted ? ScoreDocument.Both : ScoreDocument.Standard;
        draftIcon = previewIcons[entry.id] || (entry.icon ?? "electric-guitar");
        draftColour = document ? document.nextTrackColour() : "#4c78a8";
        draftTuningPreset = entry.fretted ? (entry.tuningPreset ?? "") : "";
        draftTuningNotes = entry.fretted ? (entry.tuningNotes ?? "") : "";
        draftTuningFamily = entry.fretted ? (entry.tuningFamily ?? "") : "";
        draftStringCount = entry.fretted ? (entry.stringCount ?? 0) : 0;
        draftTuningError = "";
    }

    function chooseTuning(tuningText: string) {
        if (!document || !isFretted)
            return;
        const resolved = document.resolveTuning(tuningText, draftStringCount);
        if (!resolved.valid) {
            draftTuningError = resolved.error ?? qsTr("Invalid tuning.");
            return;
        }
        draftTuningError = "";
        draftTuningPreset = resolved.preset ?? "";
        draftTuningNotes = resolved.notes ?? "";
        stopAudition();
    }

    function viewIndexFor(viewValue: int): int {
        if (viewValue === ScoreDocument.Standard)
            return 0;
        if (viewValue === ScoreDocument.Tablature)
            return 1;
        return 2;
    }

    function viewForIndex(index: int): int {
        if (index === 0)
            return ScoreDocument.Standard;
        if (index === 1)
            return ScoreDocument.Tablature;
        return ScoreDocument.Both;
    }

    function addPreset(presetId: string) {
        if (addPending || !document || !presetId || presetId.length === 0)
            return;
        addPending = true;
        stopAudition();
        const useDraft = presetId === selectedPresetId;
        const setup = useDraft ? ({
                                      name: draftName,
                                      midiProgram: draftProgram,
                                      view: draftView,
                                      icon: draftIcon,
                                      colour: draftColour,
                                      tuning: isFretted
                                              ? (draftTuningPreset.length > 0 ? draftTuningPreset
                                                                              : draftTuningNotes)
                                              : ""
                                  })
                               : ({});
        const index = document.tracks.length;
        choices.recordRecent(presetId);
        close();
        if (useDraft)
            document.addConfiguredTrack(presetId, setup);
        else
            document.addTrack(presetId, previewIcons[presetId] ?? "");
        if (document.tracks.length > index)
            added(index);
    }

    function addSelected() {
        if (selectedPresetId.length > 0)
            addPreset(selectedPresetId);
    }

    function detailText(preset): string {
        if (!preset)
            return "";
        const family = preset.familyName ?? "";
        if (preset.fretted) {
            const strings = preset.stringCount ?? 0;
            const tuning = preset.tuningNotes ?? "";
            if (strings > 0 && tuning.length > 0)
                return qsTr("%1 · %n string(s) · %2", "", strings).arg(family).arg(tuning);
            if (strings > 0)
                return qsTr("%1 · %n string(s)", "", strings).arg(family);
            return family;
        }
        const sound = preset.soundName ?? "";
        const staves = preset.staffCount ?? 1;
        if (sound.length > 0 && staves > 1)
            return qsTr("%1 · %2 · %n stave(s)", "", staves).arg(family).arg(sound);
        if (sound.length > 0)
            return family + " · " + sound;
        return family;
    }

    function configureButtons() {
        const ok = standardButton(Dialog.Ok);
        if (ok) {
            ok.objectName = "addTrackAcceptButton";
            ok.text = qsTr("Add track");
            ok.enabled = Qt.binding(() => root.selectedPresetId.length > 0 && !root.addPending);
        }
        const cancel = standardButton(Dialog.Cancel);
        if (cancel)
            cancel.objectName = "addTrackCancelButton";
    }

    objectName: "addTrackDialog"
    title: qsTr("Add track")
    modal: true
    focus: true
    width: Math.min(920, (parent ? parent.width : 920) - 48)
    standardButtons: Dialog.Ok | Dialog.Cancel

    onDocumentChanged: rebuildSearchIndex()
    Component.onCompleted: rebuildSearchIndex()

    onOpened: {
        addPending = false;
        stopAudition();
        previewIcons = {};
        configureButtons();
        categoryBeforeSearch = "";
        currentCategory = "all";
        if (searchField.text.length > 0)
            searchField.clear();
        selectFirstInstrument();
        applyPresetDefaults(selectedEntry);
        Qt.callLater(() => searchField.forceActiveFocus());
    }

    onClosed: {
        stopAudition();
        if (colourPopup.opened)
            colourPopup.close();
        categoryBeforeSearch = "";
        if (searchField.text.length > 0)
            searchField.clear();
    }

    onRejected: stopAudition()

    onAccepted: addSelected()

    InstrumentChoices {
        id: choices
    }

    CommandSearch {
        id: instrumentSearch

        remember: false
    }

    Shortcut {
        sequences: [StandardKey.Find]
        enabled: root.opened
        onActivated: {
            searchField.forceActiveFocus();
            searchField.selectAll();
        }
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: 10

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.control + 4
            radius: Theme.radiusSmall
            color: Theme.surface
            border.width: searchField.activeFocus ? 2 : 1
            border.color: searchField.activeFocus ? Theme.accentInk
                                                  : searchField.hovered ? Theme.faint : Theme.line

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 6
                spacing: 6

                Icon {
                    Layout.preferredWidth: 15
                    Layout.preferredHeight: 15
                    path: Icons.search
                    color: searchField.length > 0 ? Theme.ink : Theme.inkSoft
                }
                Field {
                    id: searchField

                    objectName: "addTrackSearchField"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    leftPadding: 0
                    rightPadding: 0
                    background: Item {}
                    placeholderText: qsTr("Search instruments (e.g. guitar, bajo, piano, batería)…")
                    Accessible.name: qsTr("Search instruments")
                    onTextChanged: root.handleSearchTextChanged()
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Down) {
                            root.moveSelection(1, false);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Up) {
                            root.moveSelection(-1, false);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_PageDown) {
                            root.moveSelection(5, false);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_PageUp) {
                            root.moveSelection(-5, false);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            root.addSelected();
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Escape && searchField.text.length > 0) {
                            root.clearSearch();
                            event.accepted = true;
                        }
                    }
                }
                IconButton {
                    id: searchClearButton

                    objectName: "addTrackSearchClear"
                    implicitWidth: Theme.toolSmall
                    implicitHeight: Theme.toolSmall
                    padding: 5
                    visible: searchField.length > 0
                    iconPath: Icons.close
                    tip: qsTr("Clear search")
                    focusPolicy: Qt.NoFocus
                    Accessible.ignored: true
                    onClicked: root.clearSearchAndFocus()
                }
            }
        }

        PreviewCard {
            objectName: "newTrackPreview"
            Layout.fillWidth: true
            visible: root.selectedEntry !== null
            title: root.selectedEntry?.name ?? ""
            detail: root.detailText(root.selectedEntry)
            icon: root.selectedEntry?.fretted ? Icons.fretboard : Icons.trackList
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(220, Math.min(440,
                                                           (root.parent ? root.parent.height : 640) - 220))
            spacing: 12
            Layout.maximumHeight: Math.max(158, (root.parent?.height ?? 640) - 320)

            ListView {
                id: categoryList

                objectName: "addTrackFamilyList"
                Layout.preferredWidth: Theme.scaled(150)
                Layout.fillHeight: true
                clip: true
                model: root.sidebarCategories
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Up)
                        root.moveCategory(-1);
                    else if (event.key === Qt.Key_Down)
                        root.moveCategory(1);
                    else if (event.key === Qt.Key_Home)
                        root.selectCategory(root.sidebarCategories[0].id);
                    else if (event.key === Qt.Key_End)
                        root.selectCategory(root.sidebarCategories[root.sidebarCategories.length - 1].id);
                    else
                        return;
                    event.accepted = true;
                }

                delegate: Item {
                    id: catWrap

                    required property var modelData
                    required property int index

                    readonly property bool showSeparator: index === 3
                    readonly property bool selected: !root.searching
                                                     && modelData.id === root.currentCategory

                    width: ListView.view ? Math.max(0, ListView.view.width - 6) : 0
                    height: Theme.control + 2 + (showSeparator ? 9 : 0)

                    Rectangle {
                        visible: catWrap.showSeparator
                        x: 6
                        y: 4
                        width: parent.width - 12
                        height: 1
                        color: Theme.line
                    }

                    Rectangle {
                        id: categoryDelegate

                        objectName: "addTrackCategory-" + catWrap.modelData.id
                        y: catWrap.showSeparator ? 9 : 0
                        width: parent.width
                        height: Theme.control + 2
                        radius: Theme.radiusSmall
                        color: catWrap.selected ? Theme.accentWash
                                                : catHover.hovered ? Theme.hover : "transparent"
                        border.width: activeFocus ? 2 : 0
                        border.color: Theme.accentInk
                        activeFocusOnTab: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: catWrap.modelData.label + ", " + catWrap.modelData.count
                        Accessible.checked: catWrap.selected

                        Keys.onSpacePressed: event => {
                            root.selectCategory(catWrap.modelData.id);
                            event.accepted = true;
                        }
                        Keys.onReturnPressed: event => {
                            root.selectCategory(catWrap.modelData.id);
                            event.accepted = true;
                        }
                        Keys.onEnterPressed: event => {
                            root.selectCategory(catWrap.modelData.id);
                            event.accepted = true;
                        }

                        HoverHandler {
                            id: catHover

                            cursorShape: Qt.PointingHandCursor
                        }
                        TapHandler {
                            onTapped: {
                                root.selectCategory(catWrap.modelData.id);
                                categoryDelegate.forceActiveFocus();
                            }
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.leftMargin: 3
                            anchors.verticalCenter: parent.verticalCenter
                            width: 3
                            height: 16
                            radius: 1.5
                            visible: catWrap.selected
                            color: Theme.accentInk
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 8
                            spacing: 6

                            PlainLabel {
                                Layout.fillWidth: true
                                text: catWrap.modelData.label
                                font.pixelSize: Theme.fontBody
                                font.weight: catWrap.selected ? Font.DemiBold : Font.Normal
                                color: catWrap.selected ? Theme.accentInk : Theme.ink
                                elide: Text.ElideRight
                            }

                            PlainLabel {
                                text: catWrap.modelData.count
                                font.pixelSize: Theme.fontCaption
                                color: catWrap.selected ? Theme.accentInk : Theme.inkSoft
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.line
            }

            Item {
                Layout.fillWidth: true
                Layout.minimumWidth: Theme.scaled(220)
                Layout.fillHeight: true

                ListView {
                    id: resultList

                    objectName: "addTrackResultList"
                    anchors.fill: parent
                    visible: root.displayedRows.length > 0
                    clip: true
                    // A row or two past the view, for Tab to go on to.
                    cacheBuffer: Theme.scaled(100)
                    spacing: 4
                    model: root.displayedRows
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: Scroll {}

                    delegate: Item {
                        id: rowDelegate

                        required property var modelData
                        required property int index

                        readonly property bool isHeading: modelData.isHeading === true
                        readonly property var preset: modelData.preset
                        readonly property string presetId: preset ? (preset.id ?? "") : ""
                        readonly property bool selected: !isHeading && index === root.currentResultIndex
                        readonly property bool starred: !isHeading && presetId.length > 0
                                                        && root.isFavourite(presetId)

                        objectName: isHeading ? ("addTrackHeading-" + modelData.section)
                                              : ("addTrackRow-" + presetId)
                        width: ListView.view ? Math.max(0, ListView.view.width - 14) : 0
                        height: isHeading ? (headingLabel.implicitHeight + 10) : (Theme.control + 16)
                        activeFocusOnTab: !isHeading
                        Accessible.role: isHeading ? Accessible.Grouping : Accessible.ListItem
                        Accessible.name: isHeading
                                         ? modelData.headingTitle
                                         : (preset ? (preset.name + ", " + root.detailText(preset)) : "")
                        Accessible.selected: selected

                        onActiveFocusChanged: {
                            if (!isHeading && activeFocus)
                                root.selectRow(index);
                        }

                        Keys.onUpPressed: event => {
                            root.moveSelection(-1, true);
                            event.accepted = true;
                        }
                        Keys.onDownPressed: event => {
                            root.moveSelection(1, true);
                            event.accepted = true;
                        }
                        Keys.onReturnPressed: event => {
                            if (!rowDelegate.isHeading)
                                root.addPreset(rowDelegate.presetId);
                            event.accepted = true;
                        }
                        Keys.onEnterPressed: event => {
                            if (!rowDelegate.isHeading)
                                root.addPreset(rowDelegate.presetId);
                            event.accepted = true;
                        }
                        Keys.onPressed: event => {
                            if (event.key === Qt.Key_PageUp) {
                                root.moveSelection(-5, true);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_PageDown) {
                                root.moveSelection(5, true);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Home) {
                                root.jumpSelection(false, true);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_End) {
                                root.jumpSelection(true, true);
                                event.accepted = true;
                            } else if (!rowDelegate.isHeading && event.key === Qt.Key_F) {
                                root.toggleFavourite(rowDelegate.presetId);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Escape && searchField.text.length > 0) {
                                root.clearSearchAndFocus();
                                event.accepted = true;
                            }
                        }

                        RowLayout {
                            visible: rowDelegate.isHeading
                            anchors.fill: parent
                            anchors.topMargin: 4
                            spacing: 8

                            PlainLabel {
                                id: headingLabel

                                text: rowDelegate.modelData.headingTitle
                                font.pixelSize: Theme.fontSmall
                                font.weight: Font.DemiBold
                                color: Theme.inkSoft
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: Theme.line
                            }
                        }

                        Rectangle {
                            visible: !rowDelegate.isHeading
                            anchors.fill: parent
                            radius: Theme.radiusCard
                            color: rowDelegate.selected ? Theme.accentWash
                                                        : rowHover.hovered ? Theme.hover : Theme.bar
                            border.width: rowDelegate.activeFocus ? 2 : 1
                            border.color: rowDelegate.activeFocus ? Theme.accentInk : Theme.line

                            Rectangle {
                                anchors.left: parent.left
                                anchors.leftMargin: 3
                                anchors.verticalCenter: parent.verticalCenter
                                width: 3
                                height: Math.max(14, parent.height - 16)
                                radius: 1.5
                                visible: rowDelegate.selected
                                color: Theme.accentInk
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 8
                                spacing: 8

                                TrackTile {
                                    id: presetTile
                                    objectName: "addTrackIcon-" + rowDelegate.presetId
                                    size: 28
                                    iconSize: 18
                                    hue: rowDelegate.selected ? Theme.accentInk : Theme.ink
                                    trackName: rowDelegate.preset?.name ?? ""
                                    readonly property string automatic: rowDelegate.preset?.icon ?? ""
                                    readonly property string key: root.previewIcons[rowDelegate.presetId] || automatic
                                    iconPath: Icons.instrument(key)
                                    Accessible.name: qsTr("Choose icon for %1").arg(trackName)
                                    ToolTip.text: Accessible.name
                                    onClicked: {
                                        root.selectRow(rowDelegate.index);
                                        instrumentIcons.presetId = rowDelegate.presetId;
                                        instrumentIcons.show(automatic, key, trackName, presetTile);
                                    }
                                    Keys.onMenuPressed: click()
                                    Keys.onReturnPressed: click()
                                    Keys.onEnterPressed: click()
                                    TapHandler {
                                        acceptedButtons: Qt.RightButton
                                        onTapped: presetTile.click()
                                    }
                                }

                                Item {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    Accessible.ignored: true

                                    HoverHandler {
                                        id: rowHover

                                        cursorShape: Qt.PointingHandCursor
                                    }
                                    TapHandler {
                                        onTapped: {
                                            root.selectRow(rowDelegate.index);
                                            rowDelegate.forceActiveFocus();
                                        }
                                        onDoubleTapped: {
                                            root.selectRow(rowDelegate.index);
                                            root.addPreset(rowDelegate.presetId);
                                        }
                                    }

                                    RowLayout {
                                        anchors.fill: parent
                                        spacing: 10

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 1

                                            PlainLabel {
                                                Layout.fillWidth: true
                                                text: rowDelegate.preset ? (rowDelegate.preset.name ?? "") : ""
                                                font.pixelSize: Theme.fontBody
                                                font.weight: rowDelegate.selected ? Font.DemiBold : Font.Normal
                                                color: Theme.ink
                                                elide: Text.ElideRight
                                            }
                                            PlainLabel {
                                                Layout.fillWidth: true
                                                text: root.detailText(rowDelegate.preset)
                                                font.pixelSize: Theme.fontCaption
                                                color: Theme.inkSoft
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }
                                }

                                AbstractButton {
                                    id: starButton

                                    objectName: "addTrackStar-" + rowDelegate.presetId
                                    Layout.preferredWidth: Theme.toolSmall
                                    Layout.preferredHeight: Theme.toolSmall
                                    hoverEnabled: true
                                    focusPolicy: Qt.TabFocus
                                    Accessible.role: Accessible.CheckBox
                                    Accessible.name: rowDelegate.starred
                                                     ? qsTr("Remove %1 from favourites")
                                                           .arg(rowDelegate.preset ? rowDelegate.preset.name : "")
                                                     : qsTr("Add %1 to favourites")
                                                           .arg(rowDelegate.preset ? rowDelegate.preset.name : "")
                                    Accessible.checked: rowDelegate.starred
                                    ToolTip.visible: hovered || visualFocus
                                    ToolTip.delay: Theme.tipDelay
                                    ToolTip.text: Accessible.name
                                    onClicked: root.toggleFavourite(rowDelegate.presetId)

                                    background: Rectangle {
                                        radius: Theme.radiusSmall
                                        color: starButton.hovered ? Theme.pressed : "transparent"
                                        border.width: starButton.visualFocus ? 2 : 0
                                        border.color: Theme.accentInk
                                    }

                                    contentItem: Icon {
                                        anchors.centerIn: parent
                                        width: 15
                                        height: 15
                                        path: Icons.star
                                        filled: rowDelegate.starred
                                        color: rowDelegate.starred ? Theme.accentInk : Theme.inkSoft
                                    }
                                }
                            }
                        }
                    }
                }

                ColumnLayout {
                    objectName: "addTrackSearchEmpty"
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 24, Theme.scaled(400))
                    visible: root.searching && root.displayedRows.length === 0
                    spacing: 8

                    PlainLabel {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("No instruments match “%1”.").arg(searchField.text.trim())
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Try an instrument name, family, or alias in English or Spanish (for example: nylon, rhodes, uke, batería, bajo).")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }
                    TextButton {
                        objectName: "addTrackEmptyClearButton"
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Clear search")
                        onClicked: root.clearSearchAndFocus()
                    }
                }

                ColumnLayout {
                    objectName: "addTrackCategoryEmpty"
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 24, Theme.scaled(360))
                    visible: !root.searching && root.displayedRows.length === 0
                    spacing: 6

                    PlainLabel {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: root.currentCategory === "favourites"
                              ? qsTr("No favourite instruments yet.")
                              : root.currentCategory === "recent"
                                ? qsTr("No recent instruments yet.")
                                : qsTr("No instruments in this family.")
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: root.currentCategory === "favourites"
                              ? qsTr("Star any instrument in the list to keep it here for quick access.")
                              : root.currentCategory === "recent"
                                ? qsTr("Instruments you add appear here automatically.")
                                : ""
                        visible: text.length > 0
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.line
            }

            Item {
                id: configPane

                objectName: "addTrackConfigPane"
                Layout.preferredWidth: Math.min(Theme.scaled(300),
                                                Math.max(Theme.scaled(220), root.availableWidth * 0.36))
                Layout.fillHeight: true

                PlainLabel {
                    anchors.centerIn: parent
                    width: parent.width - 16
                    visible: root.selectedEntry === null
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Select an instrument to preview and configure it.")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }

                Flickable {
                    id: configView

                    anchors.fill: parent
                    visible: root.selectedEntry !== null
                    clip: true
                    contentWidth: width
                    contentHeight: configColumn.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: Scroll {
                        id: configBar
                    }

                    ColumnLayout {
                        id: configColumn

                        width: Math.max(0, configPane.width - 12)
                        spacing: 10

                        // Header card: live track tile + preset summary + Audition button.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10

                            TrackTile {
                                id: previewTile

                                objectName: "addTrackPreviewTile"
                                Layout.alignment: Qt.AlignVCenter
                                size: 42
                                hue: Themes.shownTrackColour(root.draftColour)
                                iconPath: Icons.instrument(root.draftIcon)
                                trackName: root.draftName.length > 0
                                           ? root.draftName
                                           : (root.selectedEntry ? root.selectedEntry.name : "")
                                Accessible.name: qsTr("Preview appearance and choose colour")
                                onClicked: colourPopup.openFor(previewTile)
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                PlainLabel {
                                    Layout.fillWidth: true
                                    text: root.selectedEntry ? (root.selectedEntry.name ?? "") : ""
                                    font.pixelSize: Theme.fontBody
                                    font.weight: Font.DemiBold
                                    color: Theme.ink
                                    elide: Text.ElideRight
                                }
                                PlainLabel {
                                    Layout.fillWidth: true
                                    text: root.selectedEntry ? (root.selectedEntry.familyName ?? "") : ""
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.inkSoft
                                    elide: Text.ElideRight
                                }
                            }

                            TextButton {
                                id: auditionButton

                                objectName: "addTrackAuditionButton"
                                iconPath: root.isAuditioning ? Icons.pause : Icons.play
                                text: root.isAuditioning ? qsTr("Stop") : qsTr("Audition")
                                enabled: root.selectedEntry !== null
                                         && (!root.playback || !root.playback.playingSong)
                                Accessible.name: root.isAuditioning
                                                 ? qsTr("Stop instrument preview")
                                                 : qsTr("Audition instrument")
                                ToolTip.visible: hovered || visualFocus
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: root.playback && root.playback.playingSong
                                              ? qsTr("Stop score playback to audition a new instrument")
                                              : (root.isAuditioning
                                                 ? qsTr("Stop the instrument preview")
                                                 : qsTr("Hear a short preview of this instrument"))
                                onClicked: root.toggleAudition()
                            }
                        }

                        // Missing / fallback sound explanation without blocking creation.
                        Rectangle {
                            id: soundNotice

                            objectName: "addTrackSoundNotice"
                            Layout.fillWidth: true
                            visible: root.soundNoticeText.length > 0
                            implicitHeight: noticeLabel.implicitHeight + 14
                            radius: Theme.radiusSmall
                            color: Qt.alpha(Theme.warning, Theme.dark ? 0.16 : 0.12)
                            border.width: 1
                            border.color: Theme.warning

                            PlainLabel {
                                id: noticeLabel

                                objectName: "addTrackSoundNoticeLabel"
                                anchors.fill: parent
                                anchors.margins: 7
                                text: root.soundNoticeText
                                font.pixelSize: Theme.fontCaption
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }
                        }

                        // Name
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            PlainLabel {
                                text: qsTr("Name")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                            }
                            Field {
                                id: nameField

                                objectName: "addTrackNameField"
                                Layout.fillWidth: true
                                text: root.draftName
                                placeholderText: root.selectedEntry ? (root.selectedEntry.name ?? "") : ""
                                Accessible.name: qsTr("Track name")
                                onTextEdited: root.draftName = text
                                onAccepted: root.addSelected()
                            }
                        }

                        // Sound (General MIDI program or Drum kit)
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            PlainLabel {
                                text: qsTr("Sound")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                            }
                            Picker {
                                id: soundPicker

                                objectName: "addTrackSoundPicker"
                                Layout.fillWidth: true
                                visible: !root.isPercussion
                                filled: true
                                model: root.gmSoundList
                                textRole: "label"
                                valueRole: "program"
                                currentIndex: root.draftProgram
                                Accessible.name: qsTr("Sound")
                                onActivated: index => {
                                    if (index >= 0 && index < root.gmSoundList.length) {
                                        root.draftProgram = root.gmSoundList[index].program;
                                        root.stopAudition();
                                    }
                                }
                            }
                            PlainLabel {
                                objectName: "addTrackPercussionSound"
                                Layout.fillWidth: true
                                visible: root.isPercussion
                                text: qsTr("Drum kit (percussion)")
                                font.pixelSize: Theme.fontBody
                                color: Theme.ink
                                elide: Text.ElideRight
                            }
                            PlainLabel {
                                objectName: "addTrackSoundSourceLabel"
                                Layout.fillWidth: true
                                visible: (root.soundStatus.sourceName ?? "").length > 0
                                text: qsTr("Source: %1").arg(root.soundStatus.sourceName ?? "")
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                                elide: Text.ElideRight
                            }
                        }

                        // Initial view
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            PlainLabel {
                                text: qsTr("Initial view")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                            }
                            SegmentedControl {
                                id: viewSelector

                                objectName: "addTrackViewSelector"
                                Layout.fillWidth: true
                                sidePadding: 10
                                labels: [qsTr("Notation"), qsTr("Tablature"), qsTr("Both")]
                                enabledChoices: root.isFretted ? [true, true, true] : [true, false, false]
                                hints: [
                                    qsTr("Show standard notation"),
                                    root.isFretted ? qsTr("Show tablature only")
                                                   : qsTr("Tablature is only for fretted instruments"),
                                    root.isFretted ? qsTr("Show notation and tablature")
                                                   : qsTr("Tablature is only for fretted instruments")
                                ]
                                currentIndex: root.viewIndexFor(root.draftView)
                                onActivated: index => {
                                    root.draftView = root.viewForIndex(index);
                                }
                            }
                        }

                        // Icon & Colour
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4

                                PlainLabel {
                                    text: qsTr("Icon")
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.inkSoft
                                }
                                Picker {
                                    id: iconPicker

                                    objectName: "addTrackIconPicker"
                                    Layout.fillWidth: true
                                    filled: true
                                    iconSolid: true
                                    icons: root.iconPaths
                                    model: root.iconLibrary
                                    textRole: "name"
                                    valueRole: "id"
                                    currentIndex: Math.max(0, root.iconLibrary.findIndex(item => item.id === root.draftIcon))
                                    Accessible.name: qsTr("Icon")
                                    onActivated: index => {
                                        if (index >= 0 && index < root.iconLibrary.length) {
                                            root.draftIcon = root.iconLibrary[index].id;
                                            if (root.selectedPresetId.length > 0 &&
                                                root.previewIcons[root.selectedPresetId]) {
                                                const next = Object.assign({}, root.previewIcons);
                                                delete next[root.selectedPresetId];
                                                root.previewIcons = next;
                                            }
                                        }
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.preferredWidth: Theme.scaled(108)
                                spacing: 4

                                PlainLabel {
                                    text: qsTr("Colour")
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.inkSoft
                                }
                                AbstractButton {
                                    id: colourButton

                                    objectName: "addTrackColourButton"
                                    Layout.fillWidth: true
                                    implicitHeight: Theme.control
                                    hoverEnabled: true
                                    focusPolicy: Qt.TabFocus
                                    Accessible.role: Accessible.Button
                                    Accessible.name: qsTr("Track colour %1").arg(root.draftColour.toString())
                                    ToolTip.visible: hovered || visualFocus
                                    ToolTip.delay: Theme.tipDelay
                                    ToolTip.text: qsTr("Choose track colour")
                                    onClicked: colourPopup.openFor(colourButton)

                                    HoverHandler {
                                        cursorShape: Qt.PointingHandCursor
                                    }

                                    background: Rectangle {
                                        radius: Theme.radiusSmall
                                        color: colourButton.down ? Theme.pressed
                                                                 : colourButton.hovered ? Theme.hover : Theme.surface
                                        border.width: colourButton.visualFocus ? 2 : 1
                                        border.color: colourButton.visualFocus ? Theme.accentInk : Theme.line
                                    }
                                    contentItem: RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 8
                                        anchors.rightMargin: 8
                                        spacing: 6

                                        Rectangle {
                                            Layout.preferredWidth: 16
                                            Layout.preferredHeight: 16
                                            radius: Theme.radiusSmall - 1
                                            color: Themes.shownTrackColour(root.draftColour)
                                            border.width: 1
                                            border.color: Qt.alpha(Theme.ink, 0.25)
                                        }
                                        PlainLabel {
                                            Layout.fillWidth: true
                                            text: root.draftColour.toString().toUpperCase()
                                            font.family: Theme.figures(Theme.fontSmall).family
                                            font.pixelSize: Theme.fontSmall
                                            color: Theme.ink
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }
                        }

                        // Compatible tuning (fretted instruments only)
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: root.isFretted
                            spacing: 4

                            PlainLabel {
                                text: qsTr("Tuning")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                            }
                            TuningPicker {
                                id: tuningPicker

                                objectName: "addTrackTuningPicker"
                                Layout.fillWidth: true
                                filled: true
                                fixedStrings: true
                                presets: root.document ? root.document.tuningPresets : []
                                family: root.draftTuningFamily
                                preset: root.draftTuningPreset
                                notes: root.draftTuningNotes
                                onSelected: tuning => root.chooseTuning(tuning)
                            }
                            PlainLabel {
                                objectName: "addTrackTuningNotes"
                                Layout.fillWidth: true
                                text: root.draftTuningNotes
                                visible: text.length > 0
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                                elide: Text.ElideRight
                            }
                            PlainLabel {
                                id: tuningError

                                // It shows at the foot of the column, under what is in view.
                                function comeIntoView() {
                                    if (visible)
                                        configBar.show(tuningError);
                                }
                                onVisibleChanged: Qt.callLater(comeIntoView)
                                onYChanged: Qt.callLater(comeIntoView)
                                onHeightChanged: Qt.callLater(comeIntoView)

                                objectName: "addTrackTuningError"
                                Layout.fillWidth: true
                                visible: root.draftTuningError.length > 0
                                text: root.draftTuningError
                                font.pixelSize: Theme.fontCaption
                                color: Theme.dangerInk
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
        }

    Sheet {
        id: colourPopup

        readonly property var palettes: Themes.trackPalettes
        readonly property var palette: palettes[Math.min(root.colourPaletteIndex, palettes.length - 1)] ?? ({})

        function openFor(from: Item) {
            const target = root.Overlay.overlay ?? root.contentItem;
            parent = target;
            const pos = from.mapToItem(target, 0, from.height + 4);
            x = Math.max(4, Math.min(pos.x, Math.max(4, target.width - width - 4)));
            y = Math.max(4, Math.min(pos.y, Math.max(4, target.height - height - 4)));
            customColourField.text = root.draftColour.toString();
            open();
        }

        function choose(hex: string) {
            root.draftColour = hex;
            close();
        }

        objectName: "addTrackColourPopup"
        width: 236
        margins: 8
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        component ColourSwatch: AbstractButton {
            id: swatch

            required property string stored
            required property color shown
            property string name
            readonly property bool chosen: Qt.colorEqual(stored, root.draftColour)

            implicitWidth: 28
            implicitHeight: 28
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: name.length > 0 ? name : stored
            Accessible.checked: chosen
            onClicked: colourPopup.choose(stored)
            Keys.onReturnPressed: colourPopup.choose(stored)
            Keys.onEnterPressed: colourPopup.choose(stored)

            background: Rectangle {
                radius: Theme.radiusSmall
                color: swatch.shown
                border.width: swatch.visualFocus || swatch.chosen ? 2 : swatch.hovered ? 1 : 0
                border.color: swatch.visualFocus ? Theme.accentInk : Theme.ink
            }
            contentItem: Icon {
                visible: swatch.chosen
                path: Icons.check
                lineWidth: 2.4
                color: Theme.tintText
            }

            ToolTip.visible: hovered && !swatch.pressed
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: name.length > 0
                          ? qsTr("%1 · %2", "a colour's name and its code").arg(name).arg(stored)
                          : stored
        }

        contentItem: ColumnLayout {
            spacing: 10

            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("Track colour")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
            }

            Flow {
                Layout.fillWidth: true
                spacing: 4

                Repeater {
                    model: colourPopup.palettes

                    Chip {
                        required property int index
                        required property var modelData

                        objectName: "addTrackPalette" + index
                        text: modelData.name
                        on: root.colourPaletteIndex === index
                        implicitHeight: 24
                        onClicked: root.colourPaletteIndex = index
                    }
                }
            }

            GridLayout {
                objectName: "addTrackPaletteColours"
                columns: 6
                columnSpacing: 6
                rowSpacing: 6

                Repeater {
                    model: (colourPopup.palette.colours ?? []).length

                    ColourSwatch {
                        required property int index

                        stored: colourPopup.palette.colours[index]
                        shown: colourPopup.palette.shown[index]
                        name: colourPopup.palette.name
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Rectangle {
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    radius: Theme.radiusSmall
                    color: customColourField.acceptableInput
                           ? Themes.shownTrackColour(customColourField.text) : "transparent"
                    border.width: 1
                    border.color: Theme.line
                }
                Field {
                    id: customColourField

                    objectName: "addTrackColourCode"
                    Layout.fillWidth: true
                    placeholderText: "#rrggbb"
                    font.family: Theme.figures(Theme.fontBody).family
                    validator: RegularExpressionValidator {
                        regularExpression: /#?[0-9a-fA-F]{6}/
                    }
                    Accessible.name: qsTr("Colour code")
                    onAccepted: colourPopup.choose(text.startsWith("#") ? text : "#" + text)
                }
                TextButton {
                    objectName: "addTrackColourUseButton"
                    text: qsTr("Use")
                    enabled: customColourField.acceptableInput
                    onClicked: customColourField.accepted()
                }
            }
        }
    }
    }
}
