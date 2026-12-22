// SPDX-License-Identifier: AGPL-3.0-or-later
// Application and window preferences (UX-12): a keyboard-navigable category
// list on the left and live-bound settings on the right, each with its current
// value, one-sentence help, scope and individual reset. Song- and
// track-specific settings stay in the Song and Track inspectors.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property WindowState windowSettings
    required property Updates updateCheck
    required property AudioController playback
    property ScoreView view: null
    property ScoreDocument document: null
    property DocumentSet documentSet: null

    signal openKeysRequested()
    signal openMixerAppearanceRequested()
    signal chooseSoundFontRequested()
    signal chooseGuitarSfzRequested()
    signal chooseBassSfzRequested()
    signal openSongInspectorRequested()
    signal openTrackInspectorRequested()

    readonly property string scopeApp: qsTr("App")
    readonly property string scopeWindow: qsTr("Window")
    readonly property string scopeSession: qsTr("Window (session)")
    readonly property string scopeSong: qsTr("Current song")

    readonly property string activeLanguageCode: qsTr("en", "ISO 639-1 code of the active UI language")
    readonly property string languageLabel: activeLanguageCode === "es"
                                            ? qsTr("Spanish")
                                            : qsTr("English")

    readonly property var hostWindow: root.parent ? root.parent.Window.window : null
    readonly property bool hasHostNotesByClick: hostWindow !== null
                                                && hostWindow.notesByClick !== undefined
                                                && typeof hostWindow.notesByClick === "boolean"
    readonly property bool hasNotesByClickControl: hasHostNotesByClick || root.view !== null
    readonly property bool notesByClickValue: hasHostNotesByClick
                                              ? Boolean(hostWindow.notesByClick)
                                              : (root.view !== null ? root.view.notesByClick : false)
    readonly property bool hasOpenScore: root.document !== null && root.document.pageCount > 0
    readonly property string effectiveZoomFit: root.view ? root.view.fit : root.windowSettings.zoomFit
    readonly property real effectiveZoom: root.view ? root.view.zoom : root.windowSettings.zoom
    readonly property string scoreViewText: {
        if (!hasOpenScore)
            return qsTr("No song open");
        if (!root.document.hasTablature)
            return qsTr("Notation only");
        if (root.document.mixedViews)
            return qsTr("Mixed per track");
        if (root.document.view === ScoreDocument.Standard)
            return qsTr("Notation");
        if (root.document.view === ScoreDocument.Tablature)
            return qsTr("Tablature");
        return qsTr("Both");
    }

    readonly property var mouseGestures: [
        {
            id: "scoreCaret",
            scope: qsTr("Score"),
            gesture: qsTr("Left-click"),
            action: qsTr("Moves the caret to the beat and string under the pointer and parks playback there."),
            conflict: qsTr("Clicking a highlighted symbol edits that symbol; when Notes by click is on, clicking an empty notation staff inserts a note instead.")
        },
        {
            id: "scoreNotesByClick",
            scope: qsTr("Score · Notation"),
            gesture: qsTr("Shift + Left-click"),
            action: qsTr("Adds the clicked pitch to the beat's chord when Notes by click is enabled."),
            conflict: qsTr("Active only on notation staves while Notes by click is turned on.")
        },
        {
            id: "scoreMeasureMenu",
            scope: qsTr("Score"),
            gesture: qsTr("Right-click"),
            action: qsTr("Selects the beat under the pointer and opens the Measure popup."),
            conflict: ""
        },
        {
            id: "scoreZoomScroll",
            scope: qsTr("Score"),
            gesture: qsTr("Wheel / Drag / Ctrl + Wheel"),
            action: qsTr("Wheel or drag scrolls pages; Ctrl + Wheel (or pinch) zooms the score and switches fit mode to Custom."),
            conflict: qsTr("Plain Wheel scrolls rather than zooming; hold Ctrl to zoom.")
        },
        {
            id: "scoreLayoutGrips",
            scope: qsTr("Score · Guides"),
            gesture: qsTr("Drag / Double-click grip"),
            action: qsTr("Adjusts column room or barline spacing when Show layout adjustments is on; double-click edits the exact value."),
            conflict: qsTr("Press Esc during a drag to cancel without editing; handles appear only when Show layout adjustments is enabled.")
        },
        {
            id: "instrumentToggle",
            scope: qsTr("Tablature · Instrument panel"),
            gesture: qsTr("Left-click fret or key"),
            action: qsTr("Toggles the clicked fret or piano key at the caret and auditions the note."),
            conflict: ""
        },
        {
            id: "pianoRollEdit",
            scope: qsTr("Lower panel · Piano roll"),
            gesture: qsTr("Click / Drag / Right-edge drag"),
            action: qsTr("Click an empty grid cell to add a note, drag a note bar to move it, drag its right edge to resize, or right-click for the note menu."),
            conflict: qsTr("Shift + Click or Ctrl + Click modifies note selection; Esc cancels an active drag or clears selection.")
        },
        {
            id: "lanesEdit",
            scope: qsTr("Lower panel · Dynamics & Mix"),
            gesture: qsTr("Drag / Shift + Drag / Right-click"),
            action: qsTr("Drags velocity stalks or mix points; right-click opens the lane menu."),
            conflict: qsTr("Shift + Drag draws a velocity ramp in Dynamics, or adjusts in fine 1 px steps in Mix.")
        },
        {
            id: "timelineNav",
            scope: qsTr("Lower panel · Tracks timeline"),
            gesture: qsTr("Wheel / Shift + Wheel / Ctrl + Wheel"),
            action: qsTr("Wheel scrolls lanes vertically (or time on the ruler), Shift + Wheel scrolls time horizontally, and Ctrl + Wheel zooms time around the pointer."),
            conflict: qsTr("Double-click the Tracks ruler to fit the whole song.")
        },
        {
            id: "songStringSeek",
            scope: qsTr("Song string · Ruler"),
            gesture: qsTr("Click or Drag"),
            action: qsTr("Seeks playback directly to the clicked or dragged time in the song."),
            conflict: ""
        }
    ]

    function setNotesByClick(on: bool) {
        if (hasHostNotesByClick)
            hostWindow.notesByClick = on;
        else if (root.view)
            root.view.notesByClick = on;
    }

    function commandItem(commandId: string): var {
        const win = root.hostWindow;
        if (!win || !win.commandItems)
            return null;
        const items = win.commandItems;
        for (let i = 0; i < items.length; ++i) {
            if (items[i] && items[i].command === commandId)
                return items[i];
        }
        return null;
    }

    function formatClock(seconds: real): string {
        const whole = Math.max(0, Math.floor(seconds));
        const rest = whole % 60;
        return Math.floor(whole / 60) + ":" + (rest < 10 ? "0" : "") + rest;
    }

    function graphicsBackendLabel(): string {
        let apiName = qsTr("Unknown");
        switch (graphicsProbe.GraphicsInfo.api) {
        case GraphicsInfo.Direct3D11:
            apiName = "Direct3D 11";
            break;
        case GraphicsInfo.Direct3D12:
            apiName = "Direct3D 12";
            break;
        case GraphicsInfo.Metal:
            apiName = "Metal";
            break;
        case GraphicsInfo.OpenGL:
            apiName = "OpenGL";
            break;
        case GraphicsInfo.Vulkan:
            apiName = "Vulkan";
            break;
        case GraphicsInfo.Software:
            apiName = "Software";
            break;
        case GraphicsInfo.OpenVG:
            apiName = "OpenVG";
            break;
        case GraphicsInfo.Null:
            apiName = "Null";
            break;
        }
        const osName = Qt.platform.os;
        return osName && osName.length > 0 ? (apiName + " (" + osName + ")") : apiName;
    }

    function buildStatusText(): string {
        const version = updateCheck.version.length > 0
                        ? updateCheck.version : Qt.application.version;
        switch (updateCheck.status) {
        case "checking":
            return qsTr("%1 · Checking…").arg(version);
        case "up-to-date":
            return qsTr("%1 · Up to date").arg(version);
        case "new-release":
            return qsTr("%1 · %2 available").arg(version).arg(updateCheck.newVersion);
        case "new-on-main":
            return qsTr("%1 · %n update(s) on main", "", updateCheck.changes).arg(version);
        case "unknown-build":
            return qsTr("%1 · Local build").arg(version);
        case "failed":
            return qsTr("%1 · Check failed").arg(version);
        }
        return qsTr("%1 · Not checked").arg(version);
    }

    function applyZoomFit(fit: string) {
        if (root.view) {
            if (fit === "width") {
                if (root.hasOpenScore)
                    root.view.fitWidth();
                else
                    root.view.fit = "width";
            } else {
                if (root.hasOpenScore)
                    root.view.fitPage();
                else
                    root.view.fit = "page";
            }
        } else {
            root.windowSettings.zoomFit = fit;
        }
    }

    readonly property string defaultLightTheme: Themes.lightThemes.length > 0
                                                ? Themes.lightThemes[0].id : ""
    readonly property string defaultDarkTheme: Themes.darkThemes.length > 0
                                               ? Themes.darkThemes[0].id : ""

    readonly property var categories: PreferencesCatalog.categories
    readonly property var scoreStyles: [
        { id: "Bravura", name: qsTr("Bravura · Classic") },
        { id: "Leland", name: "Leland" },
        { id: "FinaleMaestro", name: "Finale Maestro" },
        { id: "Petaluma", name: qsTr("Petaluma · Jazz") },
        { id: "MuseJazz", name: "MuseJazz" },
        { id: "FinaleBroadway", name: "Finale Broadway" }
    ]
    readonly property SymbolPreferences symbolPreferences: SymbolPreferences {
        state: root.windowSettings
    }
    readonly property var staffStrokes: [
        { id: "auto", name: qsTr("Follow style") },
        { id: "straight", name: qsTr("Straight · Regular") },
        { id: "fine", name: qsTr("Straight · Fine") },
        { id: "heavy", name: qsTr("Straight · Heavy") }
    ]

    readonly property var appearances: [
        { id: "system", label: qsTr("Like the system") },
        { id: "light", label: qsTr("Light") },
        { id: "dark", label: qsTr("Dark") }
    ]
    readonly property var scalePercents: [90, 100, 110, 120]
    readonly property var pageChoices: {
        const list = [{ id: "", name: qsTr("As the theme") }];
        for (const page of Themes.pages)
            list.push(page);
        return list;
    }
    readonly property var secondDigitChoices: [
        { value: 700, label: qsTr("Within 0.7 seconds") },
        { value: 1500, label: qsTr("Within 1.5 seconds") },
        { value: 0, label: qsTr("Until another key") }
    ]
    readonly property var formats: [
        { name: "wav16", label: qsTr("WAV, 16 bits") },
        { name: "wav24", label: qsTr("WAV, 24 bits") },
        { name: "wav32f", label: qsTr("WAV, 32-bit floats") },
        { name: "flac16", label: qsTr("FLAC, 16 bits") },
        { name: "flac24", label: qsTr("FLAC, 24 bits") },
        { name: "mp3", label: qsTr("MP3") },
        { name: "ogg", label: qsTr("Ogg Vorbis") }
    ]

    function labelForId(list, id: string, fallback: string): string {
        const found = list.find(entry => entry.id === id);
        return found ? (found.name ?? found.label ?? fallback) : fallback;
    }

    function currentValueText(prefId: string): string {
        switch (prefId) {
        case "language":
            return languageLabel;
        case "checkUpdatesAtStart":
            return updateCheck.checkAtStart ? qsTr("On") : qsTr("Off");
        case "panelLayout":
            return windowSettings.remember ? qsTr("Saved automatically") : qsTr("Session only");
        case "appearance":
            return labelForId(appearances, Themes.appearance, qsTr("Like the system"));
        case "themePalette":
            return labelForId(Themes.palettes, Themes.palette, "");
        case "lightTheme":
            return labelForId(Themes.lightThemes, Themes.lightTheme, Themes.lightTheme);
        case "darkTheme":
            return labelForId(Themes.darkThemes, Themes.darkTheme, Themes.darkTheme);
        case "lightThemePage":
            return labelForId(pageChoices, Themes.lightThemePage, qsTr("As the theme"));
        case "darkThemePage":
            return labelForId(pageChoices, Themes.darkThemePage, qsTr("As the theme"));
        case "interfaceScale":
            return windowSettings.interfaceScale + " %";
        case "mixerDial":
            return MixerStyle.dials[MixerStyle.dial] ?? "";
        case "mixerMeter":
            return MixerStyle.meters[MixerStyle.meter] ?? "";
        case "mixerStereo":
            return MixerStyle.channels[MixerStyle.stereo ? 1 : 0] ?? "";
        case "secondDigit": {
            const found = secondDigitChoices.find(c => c.value === windowSettings.secondDigit);
            return found ? found.label : qsTr("Within 0.7 seconds");
        }
        case "insertMode":
            return !hasOpenScore ? qsTr("No song open")
                                 : (document.insertMode ? qsTr("Insert") : qsTr("Replace"));
        case "notesByClick":
            return notesByClickValue ? qsTr("On") : qsTr("Off");
        case "extendOnWriteAdvance":
            return windowSettings.extendOnWriteAdvance ? qsTr("On") : qsTr("Off");
        case "showVoiceGaps":
            return windowSettings.showVoiceGaps ? qsTr("On") : qsTr("Off");
        case "fillOnWriteAdvance":
            return windowSettings.fillOnWriteAdvance ? qsTr("On") : qsTr("Off");
        case "keyPreset":
            return KeyMap.presetLabel(KeyMap.preset);
        case "keyboardShortcuts": {
            KeyMap.labels;
            return KeyMap.anyChosen() ? qsTr("Customised") : qsTr("Preset defaults");
        }
        case "mouseGestures":
            return qsTr("%n gesture(s)", "", mouseGestures.length);
        case "scoreStyle":
            return labelForId(scoreStyles, windowSettings.scoreStyle, scoreStyles[0].name);
        case "staffStroke":
            return labelForId(staffStrokes, windowSettings.staffStroke, staffStrokes[0].name);
        case "symbols": {
            const id = symbolPreferences.palette;
            return symbolPreferences.isDefault
                    ? qsTr("Default")
                    : symbolPreferences.palettes.find(entry => entry.id === id)?.name ?? qsTr("Customised");
        }
        case "horizontalReading":
            return windowSettings.horizontalReading ? qsTranslate("ScoreOrientationMenu", "Horizontal")
                                                    : qsTranslate("ScoreOrientationMenu", "Vertical");
        case "continuous":
            return windowSettings.continuous ? qsTr("Continuous view") : qsTr("Page view");
        case "scoreView":
            return scoreViewText;
        case "dimInactiveVoices":
            return windowSettings.dimInactiveVoices ? qsTr("Dim inactive voices")
                                                    : qsTr("Show all voices");
        case "layoutMarks":
            return windowSettings.layoutMarks ? qsTr("On") : qsTr("Off");
        case "noteTechniques":
            return windowSettings.noteTechniques ? qsTr("On") : qsTr("Off");
        case "lowerPanelFullWidth":
            return windowSettings.lowerPanelFullWidth ? qsTr("Full window")
                                                      : qsTr("Score width");
        case "zoomFit":
            return effectiveZoomFit === "width"
                   ? qsTr("Fit width")
                   : effectiveZoomFit === "page"
                     ? qsTr("Fit page")
                     : qsTr("Custom (%1 %)").arg(Math.round(effectiveZoom * 100));
        case "scoreZoom":
            return Math.round(effectiveZoom * 100) + " %";
        case "metronome":
            return (document && document.metronome) ? qsTr("On") : qsTr("Off");
        case "countIn":
            return playback.countIn ? qsTr("On") : qsTr("Off");
        case "playbackLoop":
            if (playback.looping)
                return qsTr("A–B (%1 – %2)")
                    .arg(formatClock(playback.loopFrom)).arg(formatClock(playback.loopTo));
            if (playback.loopMarked)
                return qsTr("A marked (%1)").arg(formatClock(playback.loopFrom));
            return qsTr("Off");
        case "playbackSpeed":
            return hasOpenScore && document ? (document.speed + " %") : qsTr("No song open");
        case "followPlayback":
            return (view && view.followCursor) ? qsTr("On") : qsTr("Off");
        case "midiPedal": {
            const pedalItem = commandItem("sound.pedal");
            if (pedalItem && pedalItem.text.indexOf(":") >= 0)
                return pedalItem.text;
            return pedalItem ? qsTr("Configure…") : qsTr("Window only");
        }
        case "outputDevice":
            return playback.outputDeviceName.length > 0
                   ? playback.outputDeviceType + " / " + playback.outputDeviceName
                   : qsTr("System default");
        case "deviceFormat":
            return playback.deviceDescription.length > 0
                   ? playback.deviceDescription : qsTr("Opens on play");
        case "soundFont":
            return playback.loadingSoundFont
                   ? qsTr("Opening…")
                   : playback.soundFontName.length > 0
                     ? playback.soundFontName
                     : qsTr("Built-in synthesizer");
        case "guitarSfz":
            return playback.guitarSfzName.length > 0 ? playback.guitarSfzName : qsTr("None");
        case "bassSfz":
            return playback.bassSfzName.length > 0 ? playback.bassSfzName : qsTr("None");
        case "audioFormat": {
            const found = formats.find(f => f.name === playback.audioFormat);
            return found ? found.label : playback.audioFormat;
        }
        case "crashRecovery":
            return (documentSet !== null && documentSet.recoveryFolder.length > 0)
                   ? qsTr("Every 5 seconds") : qsTr("Off");
        case "atomicSaving":
            return qsTr("Atomic save");
        case "layoutCache":
            return qsTr("Up to 6 views / 128 MB");
        case "audioEngine":
            return playback.deviceDescription.length > 0
                   ? qsTr("Device active") : qsTr("Idle until play");
        case "graphicsBackend":
            return graphicsBackendLabel();
        case "buildUpdates":
            return buildStatusText();
        case "diagnosticPaths":
            return (documentSet !== null && documentSet.recoveryFolder.length > 0)
                   ? qsTr("Active") : qsTr("Recovery off");
        }
        return "";
    }

    readonly property real navigationWidth: Math.min(width * 0.26, Theme.scaled(202))
    property int currentCategory: 0
    readonly property string activeCategoryId: categories[currentCategory]?.id ?? "general"

    property var expandedSections: ({})
    property int categoryBeforeSearch: -1
    property bool suppressRestoreOnClear: false
    property int currentSearchResult: -1
    property string pendingFocusPrefId: ""
    readonly property bool searching: searchField.text.trim().length > 0

    function isSectionExpanded(sectionId: string): bool {
        return sectionId.length === 0 || !!expandedSections[sectionId];
    }

    function setSectionExpanded(sectionId: string, expanded: bool) {
        if (sectionId.length === 0)
            return;
        const next = Object.assign({}, expandedSections);
        next[sectionId] = expanded;
        expandedSections = next;
    }

    function rebuildSearchIndex() {
        prefSearch.setCommands(PreferencesCatalog.entries.map(entry => ({
            id: entry.prefId,
            name: entry.title,
            group: PreferencesCatalog.categoryPath(entry.prefId),
            words: entry.description + " " + entry.keywords,
            enabled: true
        })));
    }

    function handleSearchTextChanged() {
        const active = searchField.text.trim().length > 0;
        if (active) {
            if (categoryBeforeSearch < 0)
                categoryBeforeSearch = currentCategory;
            prefSearch.find(searchField.text);
            currentSearchResult = prefSearch.count > 0 ? 0 : -1;
            searchResultsList.positionViewAtBeginning();
        } else {
            currentSearchResult = -1;
            if (suppressRestoreOnClear) {
                suppressRestoreOnClear = false;
                categoryBeforeSearch = -1;
            } else if (categoryBeforeSearch >= 0) {
                const prev = categoryBeforeSearch;
                categoryBeforeSearch = -1;
                selectCategory(prev);
            }
        }
    }

    function clearSearch() {
        if (searchField.text.length > 0)
            searchField.clear();
    }

    function moveSearchSelection(delta: int, focusDelegate: bool) {
        const count = prefSearch.count;
        if (count <= 0)
            return;
        const base = currentSearchResult < 0 ? 0 : currentSearchResult;
        const next = Math.max(0, Math.min(count - 1, base + delta));
        currentSearchResult = next;
        searchResultsList.positionViewAtIndex(next, ListView.Contain);
        if (focusDelegate) {
            const item = searchResultsList.itemAtIndex(next);
            if (item)
                item.forceActiveFocus(Qt.TabFocusReason);
        }
    }

    function activateSelectedSearchResult() {
        if (currentSearchResult >= 0)
            activateSearchResult(currentSearchResult);
        else if (prefSearch.count > 0)
            activateSearchResult(0);
    }

    function activateSearchResult(row: int) {
        if (row < 0 || row >= prefSearch.count)
            return;
        const cmdIndex = prefSearch.commandAt(row);
        if (cmdIndex < 0 || cmdIndex >= PreferencesCatalog.entries.length)
            return;
        const entry = PreferencesCatalog.entries[cmdIndex];
        suppressRestoreOnClear = true;
        openPreference(entry.prefId);
    }

    function findObjectByName(item, name: string) {
        if (!item)
            return null;
        if (item.objectName === name)
            return item;
        const children = item.children;
        if (!children)
            return null;
        for (let i = 0; i < children.length; ++i) {
            const found = findObjectByName(children[i], name);
            if (found)
                return found;
        }
        return null;
    }

    function hasDescendantFocus(container): bool {
        const win = searchField.Window.window;
        let current = win ? win.activeFocusItem : null;
        while (current) {
            if (current === container)
                return true;
            current = current.parent;
        }
        return false;
    }

    function findFocusableTarget(item) {
        if (!item || !item.visible || !item.enabled)
            return null;
        if (item.activeFocusOnTab)
            return item;
        if (item.currentChoice && item.currentChoice.visible && item.currentChoice.enabled
                && item.currentChoice.activeFocusOnTab)
            return item.currentChoice;
        const children = item.children;
        if (!children)
            return null;
        for (let i = 0; i < children.length; ++i) {
            const found = findFocusableTarget(children[i]);
            if (found)
                return found;
        }
        return null;
    }

    function ensureVisibleInPage(item) {
        if (!item || !pageFlickable)
            return;
        const pos = item.mapToItem(pageColumn, 0, 0);
        const top = pos.y;
        const bottom = pos.y + item.height;
        const viewTop = pageFlickable.contentY;
        const viewBottom = viewTop + pageFlickable.height;
        const maxScroll = Math.max(0, pageFlickable.contentHeight - pageFlickable.height);
        if (top < viewTop)
            pageFlickable.contentY = Math.max(0, top - 8);
        else if (bottom > viewBottom)
            pageFlickable.contentY = Math.min(maxScroll, bottom - pageFlickable.height + 8);
    }

    function applyPendingPreferenceFocus() {
        const prefId = pendingFocusPrefId;
        if (prefId.length === 0)
            return;
        if (categoryPageLoader.status !== Loader.Ready || !categoryPageLoader.item) {
            Qt.callLater(applyPendingPreferenceFocus);
            return;
        }
        const row = findObjectByName(categoryPageLoader.item, "prefRow-" + prefId);
        const control = findObjectByName(categoryPageLoader.item, "prefControl-" + prefId);
        pendingFocusPrefId = "";
        const target = findFocusableTarget(control) ?? findFocusableTarget(row);
        if (target)
            target.forceActiveFocus(Qt.TabFocusReason);
        if (row)
            Qt.callLater(() => ensureVisibleInPage(row));
    }

    property int appearanceTab: 0
    function selectAppearanceTab(index: int) {
        appearanceTab = index;
        helpTitle = "";
        helpBody = "";
        if (index === 2)
            setSectionExpanded("mixerStyle", true);
        pageFlickable.contentY = 0;
    }

    function openPreference(prefId: string): bool {
        const entry = PreferencesCatalog.entryById(prefId);
        if (!entry)
            return false;
        categoryBeforeSearch = -1;
        if (searchField.text.length > 0) {
            suppressRestoreOnClear = true;
            searchField.clear();
        }
        if (entry.sectionId.length > 0)
            setSectionExpanded(entry.sectionId, true);
        if (entry.categoryId === "appearance")
            selectAppearanceTab(entry.sectionId === "mixerStyle" ? 2 : prefId === "interfaceScale" ? 1 : 0);
        pendingFocusPrefId = prefId;
        selectCategoryById(entry.categoryId);
        if (!opened)
            open();
        else
            Qt.callLater(applyPendingPreferenceFocus);
        return true;
    }

    signal symbolRequested(string symbol)
    /// Opens the page of the symbols at the one with this id.
    function openSymbol(symbol: string) {
        openPreference("symbols");
        Qt.callLater(() => symbolRequested(symbol));
    }

    function selectCategory(index: int) {
        if (index < 0 || index >= categories.length || index === currentCategory)
            return;
        currentCategory = index;
        pageFlickable.contentY = 0;
        if (categories[index].id === "audio" && playback.outputDevices.length === 0
                && !playback.listingOutputDevices)
            playback.listOutputDevices();
    }

    function selectCategoryById(id: string): bool {
        const index = categories.findIndex(entry => entry.id === id);
        if (index < 0)
            return false;
        selectCategory(index);
        return true;
    }

    function moveCategory(delta: int) {
        const next = Math.max(0, Math.min(categories.length - 1, currentCategory + delta));
        if (next === currentCategory)
            return;
        selectCategory(next);
        categoryList.positionViewAtIndex(next, ListView.Contain);
        const item = categoryList.itemAtIndex(next);
        if (item)
            item.forceActiveFocus();
    }

    function jumpCategory(index: int) {
        const bounded = Math.max(0, Math.min(categories.length - 1, index));
        selectCategory(bounded);
        categoryList.positionViewAtIndex(bounded, ListView.Contain);
        const item = categoryList.itemAtIndex(bounded);
        if (item)
            item.forceActiveFocus();
    }

    objectName: "preferencesDialog"
    title: qsTr("Settings")
    modal: true
    focus: true
    readonly property bool compact: Theme.compactSettings
    readonly property int rowHeight: Theme.scaled(compact ? 34 : height < 780 ? 36 : 38)
    property string helpTitle: ""
    property string helpBody: ""

    // The inspector follows the highlighted choice, including keyboard focus.
    // The actual setting still changes only in its control's activation handler.
    property var candidate: null

    function previewChoice(control: Item, proposing: bool) {
        if (proposing)
            candidate = control;
        else if (candidate === control)
            candidate = null;
    }

    onCurrentCategoryChanged: {
        candidate = null;
        helpTitle = "";
        helpBody = "";
    }
    width: Math.min(1090, (parent ? parent.width : 1090) - 32)
    height: Math.min(854, (parent ? parent.height : 854) - 32)
    standardButtons: Dialog.Close

    Component.onCompleted: rebuildSearchIndex()

    onOpened: {
        pageFlickable.contentY = 0;
        if (pendingFocusPrefId.length > 0) {
            Qt.callLater(applyPendingPreferenceFocus);
        } else {
            searchField.forceActiveFocus();
            Qt.callLater(() => {
                if (root.opened && root.pendingFocusPrefId.length === 0
                        && !categoryList.activeFocus
                        && !searchResultsList.activeFocus
                        && !hasDescendantFocus(pageFlickable)) {
                    searchField.forceActiveFocus();
                }
            });
        }
    }

    onClosed: {
        candidate = null;
        helpTitle = "";
        helpBody = "";
        pendingFocusPrefId = "";
        categoryBeforeSearch = -1;
        if (searchField.text.length > 0) {
            suppressRestoreOnClear = true;
            searchField.clear();
        }
    }

    CommandSearch {
        id: prefSearch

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

    component PreferencePicker: PopupComboBox {
        id: picker

        readonly property string before: currentText
        readonly property int proposedIndex: popup.visible ? highlightedIndex : -1
        readonly property string after: proposedIndex >= 0 ? textAt(proposedIndex) : ""
        readonly property bool proposing: visible && enabled && after.length > 0 && after !== before
        onProposingChanged: root.previewChoice(picker, proposing)
    }

    component PreferenceSegments: SegmentedControl {
        id: segments

        sidePadding: Theme.scaled(8)
        property int proposedIndex: -1
        readonly property string before: labels[currentIndex] ?? ""
        readonly property string after: labels[proposedIndex] ?? ""
        readonly property bool proposing: visible && enabled && after.length > 0 && after !== before
        onPreviewed: index => proposedIndex = index
        onProposingChanged: root.previewChoice(segments, proposing)
    }

    component PreferenceSwitch: AbstractButton {
        id: toggle
        hoverEnabled: true
        property int proposedIndex: -1
        readonly property string before: currentIndex ? qsTr("On") : qsTr("Off")
        readonly property string after: proposedIndex ? qsTr("On") : qsTr("Off")
        readonly property bool inspecting: visible && enabled && (hovered || visualFocus)
        readonly property bool proposing: inspecting && proposedIndex >= 0 && proposedIndex !== currentIndex
        onInspectingChanged: proposedIndex = inspecting ? 1 - currentIndex : -1
        onProposingChanged: root.previewChoice(toggle, proposing)
        required property int currentIndex
        signal activated(int index)
        implicitWidth: Theme.scaled(38)
        implicitHeight: Theme.control
        focusPolicy: Qt.StrongFocus
        required property string settingId
        objectName: "prefControl-" + settingId
        Accessible.name: PreferencesCatalog.entryById(settingId)?.title ?? ""
        Accessible.role: Accessible.CheckBox
        Accessible.checked: currentIndex === 1
        opacity: enabled ? 1 : 0.45
        onClicked: activated(1 - currentIndex)
        background: Rectangle {
            anchors.centerIn: parent
            width: Theme.scaled(36)
            height: Theme.scaled(20)
            radius: height / 2
            color: toggle.currentIndex ? Theme.accent : Theme.inkSoft
            border.width: toggle.visualFocus ? 2 : 0
            border.color: Theme.ink
            Rectangle {
                height: parent.height - 6
                width: height
                radius: height / 2
                y: 3
                x: toggle.currentIndex ? parent.width - width - 3 : 3
                color: toggle.currentIndex ? Theme.accentText : Theme.surface
            }
        }
    }

    component PreferencePair: GridLayout {
        Layout.fillWidth: true
        columns: root.compact && pageFlickable.width >= Theme.scaled(760) ? 2 : 1
        uniformCellWidths: true
        columnSpacing: 24
        rowSpacing: 0
    }

    component PreferenceRow: FocusScope {
        id: prefRow

        required property string prefId
        readonly property var meta: PreferencesCatalog.entryById(prefId)
        property string title: meta ? meta.title : ""
        required property string scope
        property string valueText: root.currentValueText(prefId)
        property string helpText: meta ? meta.description : ""
        property bool isDefault: true
        property bool showReset: true
        property bool restartRequired: false
        property string noticeText: ""
        property bool noticeWarning: false
        default property alias controlData: controlSlot.data
        signal resetRequested()

        function describe() {
            root.helpTitle = title + "  ·  " + scope;
            root.helpBody = helpText;
        }

        objectName: "prefRow-" + prefId
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 1
        implicitHeight: Math.max(root.rowHeight, rowColumn.implicitHeight + 4)
        onActiveFocusChanged: if (activeFocus) {
            describe();
            root.ensureVisibleInPage(prefRow);
        }

        HoverHandler {
            id: rowHover
            blocking: false
            onHoveredChanged: if (hovered) prefRow.describe()
        }
        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusSmall
            color: rowHover.hovered || prefRow.activeFocus ? Theme.accentWash : "transparent"
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.line
            opacity: 0.55
        }
        ColumnLayout {
            id: rowColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3

            GridLayout {
                Layout.fillWidth: true
                columns: prefRow.width < actions.implicitWidth + Theme.scaled(144) ? 1 : 2
                columnSpacing: 8
                rowSpacing: 3
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    PlainLabel {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: prefRow.title
                        font.pixelSize: Theme.fontBody
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }
                    PlainLabel {
                        objectName: "prefRestart-" + prefRow.prefId
                        visible: prefRow.restartRequired
                        text: qsTr("Requires restart")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.dangerInk
                    }
                    PlainLabel {
                        objectName: "prefScope-" + prefRow.prefId
                        visible: false
                        text: prefRow.scope
                    }
                }
                RowLayout {
                    id: actions
                    Layout.alignment: Qt.AlignRight
                    spacing: 6
                    PlainLabel {
                        objectName: "prefValue-" + prefRow.prefId
                        visible: !controlSlot.children.length || !prefRow.showReset
                        Layout.maximumWidth: Theme.scaled(190)
                        text: prefRow.valueText
                        font.pixelSize: Theme.fontSmall
                        color: Theme.accentInk
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        id: controlSlot
                        spacing: 6
                    }
                    IconButton {
                        id: reset

                        objectName: "prefReset-" + prefRow.prefId
                        readonly property string before: prefRow.valueText
                        readonly property string after: qsTr("Default")
                        readonly property int proposedIndex: -1
                        readonly property bool proposing: visible && enabled && (hovered || visualFocus)
                        onProposingChanged: root.previewChoice(reset, proposing)
                        visible: prefRow.showReset && !prefRow.isDefault
                        iconPath: Icons.undo
                        tip: qsTr("Reset %1").arg(prefRow.title)
                        enabled: !prefRow.isDefault
                        onClicked: prefRow.resetRequested()
                    }
                }
            }
            Label {
                objectName: "prefNotice-" + prefRow.prefId
                Layout.fillWidth: true
                visible: prefRow.noticeText.length > 0
                text: prefRow.noticeText
                font.pixelSize: Theme.fontSmall
                color: prefRow.noticeWarning ? Theme.dangerInk : Theme.inkSoft
                wrapMode: Text.Wrap
            }
        }
    }

    component SectionHeading: RowLayout {
        id: heading

        required property string title

        Layout.fillWidth: true
        Layout.topMargin: 14
        Layout.bottomMargin: 5
        spacing: 8

        PlainLabel {
            text: heading.title
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.inkSoft
        }
        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: Theme.line
        }
    }

    component CategoryNote: Label {
        Layout.fillWidth: true
        Layout.topMargin: 2
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }

    component FoldableSection: ColumnLayout {
        id: section

        required property string sectionId
        required property string title
        property string summary: ""
        readonly property bool expanded: root.isSectionExpanded(sectionId)
        default property alias contentData: sectionBody.data

        objectName: "prefSection-" + sectionId
        Layout.fillWidth: true
        spacing: 8

        AbstractButton {
            id: sectionToggle

            objectName: "prefSectionToggle-" + section.sectionId
            Layout.fillWidth: true
            implicitHeight: Math.max(Theme.control, toggleRow.implicitHeight + 10)
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.role: Accessible.Button
            Accessible.name: section.title
            Accessible.description: section.summary
            Accessible.expandable: true
            Accessible.expanded: section.expanded
            onClicked: root.setSectionExpanded(section.sectionId, !section.expanded)
            Keys.onReturnPressed: event => {
                root.setSectionExpanded(section.sectionId, !section.expanded);
                event.accepted = true;
            }
            Keys.onEnterPressed: event => {
                root.setSectionExpanded(section.sectionId, !section.expanded);
                event.accepted = true;
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: sectionToggle.hovered ? Theme.hover : Theme.bar
                border.width: sectionToggle.visualFocus ? 2 : 1
                border.color: sectionToggle.visualFocus ? Theme.accentInk : Theme.line
            }

            contentItem: RowLayout {
                id: toggleRow

                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 8

                Icon {
                    width: 14
                    height: 14
                    path: section.expanded ? Icons.chevronDown : Icons.chevronRight
                    color: Theme.inkSoft
                }
                PlainLabel {
                    Layout.fillWidth: true
                    text: section.title
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }
                PlainLabel {
                    visible: !section.expanded && section.summary.length > 0
                    text: section.summary
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                }
            }
        }

        ColumnLayout {
            id: sectionBody

            Layout.fillWidth: true
            spacing: 10
            visible: section.expanded
        }
    }

    contentItem: ColumnLayout {
        spacing: 10

        Item {
            id: graphicsProbe

            visible: false
            width: 0
            height: 0
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 14
            Rectangle {
                Layout.fillWidth: root.searching
                Layout.preferredWidth: root.navigationWidth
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
                        width: 15
                        height: 15
                        path: Icons.search
                        color: searchField.length > 0 ? Theme.ink : Theme.inkSoft
                    }
                    Field {
                        id: searchField

                        objectName: "preferencesSearchField"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        leftPadding: 0
                        rightPadding: 0
                        background: Item {}
                        placeholderText: qsTr("Search settings")
                        Accessible.name: qsTr("Search settings")
                        onTextChanged: root.handleSearchTextChanged()
                        Keys.onPressed: event => {
                            if (event.key === Qt.Key_Down && root.searching) {
                                root.moveSearchSelection(1, false);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Up && root.searching) {
                                root.moveSearchSelection(-1, false);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_PageDown && root.searching) {
                                root.moveSearchSelection(5, false);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_PageUp && root.searching) {
                                root.moveSearchSelection(-5, false);
                                event.accepted = true;
                            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                       && root.searching) {
                                root.activateSelectedSearchResult();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Escape && searchField.text.length > 0) {
                                root.clearSearch();
                                event.accepted = true;
                            }
                        }
                    }
                    IconButton {
                        id: searchClearButton

                        objectName: "preferencesSearchClear"
                        implicitWidth: Theme.toolSmall
                        implicitHeight: Theme.toolSmall
                        padding: 5
                        visible: searchField.length > 0
                        iconPath: Icons.close
                        tip: qsTr("Clear search")
                        focusPolicy: Qt.NoFocus
                        Accessible.ignored: true
                        onClicked: {
                            root.clearSearch();
                            searchField.forceActiveFocus();
                        }
                    }
                }
            }

            PlainLabel {
                objectName: "preferencesCategoryTitle"
                Layout.fillWidth: true
                Layout.leftMargin: 11
                Layout.minimumWidth: 0
                visible: !root.searching
                text: root.categories[root.currentCategory]?.label ?? ""
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }
            PreferenceSegments {
                visible: !root.searching
                objectName: "preferencesDensity"
                labels: [qsTr("Comfortable"), qsTr("Compact")]
                currentIndex: root.compact ? 1 : 0
                onActivated: index => Theme.compactSettings = index === 1
            }
        }

        Item {
            id: searchPane

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 120
            visible: root.searching

            ListView {
                id: searchResultsList

                objectName: "preferencesSearchList"
                anchors.fill: parent
                visible: prefSearch.count > 0
                clip: true
                cacheBuffer: 0
                spacing: 6
                model: prefSearch
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                delegate: Rectangle {
                    id: resultDelegate

                    required property int index
                    required property string marked
                    required property string group

                    readonly property int entryIndex: prefSearch.revision >= 0
                                                      ? prefSearch.commandAt(index) : -1
                    readonly property var prefEntry: (entryIndex >= 0
                                                      && entryIndex < PreferencesCatalog.entries.length)
                                                     ? PreferencesCatalog.entries[entryIndex] : null
                    readonly property string prefId: prefEntry ? prefEntry.prefId : ""
                    readonly property string valueText: prefId.length > 0
                                                        ? root.currentValueText(prefId) : ""
                    readonly property bool selected: index === root.currentSearchResult

                    objectName: prefId.length > 0 ? ("prefSearchResult-" + prefId) : ""
                    width: ListView.view ? Math.max(0, ListView.view.width - 14) : 0
                    implicitHeight: resultColumn.implicitHeight + 16
                    height: implicitHeight
                    radius: Theme.radiusCard
                    color: selected ? Theme.accentWash
                                    : resultHover.hovered ? Theme.hover : Theme.bar
                    border.width: activeFocus ? 2 : 1
                    border.color: activeFocus ? Theme.accentInk : Theme.line
                    activeFocusOnTab: true
                    Accessible.role: Accessible.ListItem
                    Accessible.name: prefEntry
                                     ? (prefEntry.title + ", " + group + ", " + valueText)
                                     : qsTr("Setting")
                    Accessible.selected: selected

                    onActiveFocusChanged: {
                        if (activeFocus) {
                            root.currentSearchResult = index;
                            ListView.view.positionViewAtIndex(index, ListView.Contain);
                        }
                    }

                    Keys.onUpPressed: event => {
                        root.moveSearchSelection(-1, true);
                        event.accepted = true;
                    }
                    Keys.onDownPressed: event => {
                        root.moveSearchSelection(1, true);
                        event.accepted = true;
                    }
                    Keys.onReturnPressed: event => {
                        root.activateSearchResult(resultDelegate.index);
                        event.accepted = true;
                    }
                    Keys.onEnterPressed: event => {
                        root.activateSearchResult(resultDelegate.index);
                        event.accepted = true;
                    }
                    Keys.onSpacePressed: event => {
                        root.activateSearchResult(resultDelegate.index);
                        event.accepted = true;
                    }
                    Keys.onEscapePressed: event => {
                        root.clearSearch();
                        searchField.forceActiveFocus();
                        event.accepted = true;
                    }

                    HoverHandler {
                        id: resultHover

                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: root.activateSearchResult(resultDelegate.index)
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.leftMargin: 3
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: Math.max(14, parent.height - 16)
                        radius: 1.5
                        visible: resultDelegate.selected
                        color: Theme.accentInk
                    }

                    ColumnLayout {
                        id: resultColumn

                        anchors.fill: parent
                        anchors.margins: 8
                        anchors.leftMargin: 12
                        spacing: 3

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Label {
                                Layout.fillWidth: true
                                text: resultDelegate.marked
                                textFormat: Text.StyledText
                                font.pixelSize: Theme.fontBody
                                font.weight: Font.DemiBold
                                color: Theme.ink
                                elide: Text.ElideRight
                            }
                            PlainLabel {
                                objectName: resultDelegate.prefId.length > 0
                                            ? ("prefSearchPath-" + resultDelegate.prefId) : ""
                                Layout.maximumWidth: Theme.scaled(220)
                                text: resultDelegate.group
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                                elide: Text.ElideMiddle
                            }
                            PlainLabel {
                                objectName: resultDelegate.prefId.length > 0
                                            ? ("prefSearchValue-" + resultDelegate.prefId) : ""
                                Layout.maximumWidth: Theme.scaled(190)
                                text: resultDelegate.valueText
                                font.pixelSize: Theme.fontSmall
                                font.weight: Font.DemiBold
                                color: Theme.accentInk
                                elide: Text.ElideRight
                            }
                        }

                        PlainLabel {
                            Layout.fillWidth: true
                            text: resultDelegate.prefEntry ? resultDelegate.prefEntry.description : ""
                            font.pixelSize: Theme.fontSmall
                            color: Theme.inkSoft
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            ColumnLayout {
                objectName: "preferencesSearchEmpty"
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, Theme.scaled(460))
                visible: root.searching && prefSearch.count === 0
                spacing: 6

                PlainLabel {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No settings match “%1”.").arg(searchField.text.trim())
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    wrapMode: Text.Wrap
                }
                PlainLabel {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Try a setting name, a category like Appearance or Playback, or a term such as theme, click, or export.")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            visible: !root.searching
            spacing: 12

            ListView {
                id: categoryList

                objectName: "preferencesCategoryList"
                Layout.preferredWidth: root.navigationWidth
                Layout.fillHeight: true
                clip: true
                model: root.categories
                currentIndex: root.currentCategory
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                Keys.onShortcutOverride: event => {
                    if (event.modifiers === Qt.NoModifier
                            && (event.key === Qt.Key_Up || event.key === Qt.Key_Down
                                || event.key === Qt.Key_Home || event.key === Qt.Key_End)) {
                        event.accepted = true;
                    }
                }
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Up)
                        root.moveCategory(-1);
                    else if (event.key === Qt.Key_Down)
                        root.moveCategory(1);
                    else if (event.key === Qt.Key_Home)
                        root.jumpCategory(0);
                    else if (event.key === Qt.Key_End)
                        root.jumpCategory(root.categories.length - 1);
                    else
                        return;
                    event.accepted = true;
                }

                delegate: Rectangle {
                    id: categoryDelegate

                    required property var modelData
                    required property int index

                    readonly property bool selected: index === root.currentCategory

                    objectName: "preferencesCategory-" + modelData.id
                    width: ListView.view.width - 6
                    height: Theme.scaled(41)
                    radius: Theme.radiusSmall
                    color: selected ? Theme.accentWash : hover.hovered ? Theme.hover : "transparent"
                    border.width: activeFocus ? 2 : 0
                    border.color: Theme.accentInk
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.label
                    Accessible.checked: selected

                    onActiveFocusChanged: {
                        if (activeFocus)
                            ListView.view.positionViewAtIndex(index, ListView.Contain);
                    }

                    Keys.onSpacePressed: event => {
                        root.selectCategory(index);
                        event.accepted = true;
                    }
                    Keys.onReturnPressed: event => {
                        root.selectCategory(index);
                        event.accepted = true;
                    }
                    Keys.onEnterPressed: event => {
                        root.selectCategory(index);
                        event.accepted = true;
                    }

                    HoverHandler {
                        id: hover

                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: {
                            root.selectCategory(index);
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
                        visible: categoryDelegate.selected
                        color: Theme.accentInk
                    }

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        width: Theme.icon
                        height: Theme.icon
                        path: [Icons.knob, Icons.eye, Icons.notesByClick, Icons.notation,
                               Icons.play, Icons.sound, Icons.open, Icons.board][categoryDelegate.index]
                        color: categoryDelegate.selected ? Theme.accentInk : Theme.inkSoft
                    }
                    PlainLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.icon + 22
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        text: categoryDelegate.modelData.label
                        font.pixelSize: Theme.fontBody
                        font.weight: categoryDelegate.selected ? Font.DemiBold : Font.Normal
                        color: categoryDelegate.selected ? Theme.accentInk : Theme.ink
                        elide: Text.ElideRight
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.line
            }

            Flickable {
                id: pageFlickable

                objectName: "preferencesPageFlickable"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: pageColumn.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                ColumnLayout {
                    id: pageColumn

                    width: Math.max(0, pageFlickable.width - 14)
                    spacing: 10

                    Loader {
                        id: categoryPageLoader

                        objectName: "preferencesPageLoader"
                        Layout.fillWidth: true
                        sourceComponent: {
                            switch (root.activeCategoryId) {
                            case "general":
                                return generalPage;
                            case "appearance":
                                return appearancePage;
                            case "editor":
                                return editorPage;
                            case "score":
                                return scorePage;
                            case "playback":
                                return playbackPage;
                            case "audio":
                                return audioPage;
                            case "files":
                                return filesPage;
                            case "advanced":
                                return advancedPage;
                            }
                            return generalPage;
                        }
                    }
                }
            }
        }

        // Direct song and track questions to their inspectors.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.max(Theme.scaled(80), inspectorRow.implicitHeight + 16)
            radius: Theme.radiusSmall
            color: Theme.bar
            border.color: Theme.line

            RowLayout {
                id: inspectorRow

                anchors.fill: parent
                anchors.margins: 8
                spacing: 10

                Row {
                    id: swatches

                    // Use the palette assigned to the candidate theme, without applying it.
                    readonly property var samples: {
                        if (!root.candidate)
                            return [];
                        const index = root.candidate.proposedIndex;
                        const control = root.candidate.objectName;
                        let theme = "";
                        if (control === "prefControl-lightTheme")
                            theme = Themes.lightThemes[index]?.id;
                        else if (control === "prefControl-darkTheme")
                            theme = Themes.darkThemes[index]?.id;
                        else if (control === "prefControl-appearance" && index > 0)
                            theme = index === 1 ? Themes.lightTheme : Themes.darkTheme;
                        if (!theme)
                            return [];
                        const palettes = Themes.palettesFor(theme);
                        const selected = palettes.find(one => one.id === Themes.paletteChoices[theme]) ?? palettes[0];
                        return selected?.samples ?? [];
                    }
                    visible: samples.length > 0
                    spacing: 2
                    Repeater {
                        model: swatches.samples
                        delegate: Rectangle {
                            required property var modelData

                            width: Theme.scaled(10)
                            height: Theme.control
                            radius: 2
                            color: modelData
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 2
                    PlainLabel {
                        objectName: "preferencePreview"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: root.candidate ? (root.candidate.before ? root.candidate.before + " → " : "")
                                                    + root.candidate.after
                            : root.helpTitle || qsTr("Changes apply immediately")
                        font.weight: Font.DemiBold
                        font.pixelSize: Theme.fontBody
                        color: Theme.accentInk
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "preferencesContextHelp"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: root.candidate && root.helpTitle ? root.helpTitle : root.helpBody
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                    Label {
                        visible: !root.helpBody && !root.candidate
                        objectName: "preferencesInspectorNote"
                        Layout.fillWidth: true
                        text: qsTr("Song and Track settings are in View. Paper settings are in Layout.")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }
                }
                TextButton {
                    objectName: "preferencesOpenInspector"
                    visible: root.document !== null && root.document.pageCount > 0
                    text: PanelNames.title("song")
                    onClicked: {
                        root.close();
                        root.openSongInspectorRequested();
                    }
                }
                TextButton {
                    objectName: "preferencesOpenTrack"
                    visible: root.document !== null && root.document.pageCount > 0
                    text: PanelNames.title("track")
                    onClicked: {
                        root.close();
                        root.openTrackInspectorRequested();
                    }
                }
            }
        }
    }

    Component {
        id: generalPage

        ColumnLayout {
            spacing: 1

            SectionHeading {
                title: qsTr("Language")
            }

            PreferenceRow {
                prefId: "language"
                scope: root.scopeApp
                showReset: false
                restartRequired: true
                noticeText: qsTr("Changing the launch language (--language) takes effect after restarting Ghostnote.")
            }

            SectionHeading {
                title: qsTr("Startup and windows")
            }

            PreferenceRow {
                prefId: "checkUpdatesAtStart"
                title: qsTr("Check for updates at start")
                scope: root.scopeApp
                valueText: root.updateCheck.checkAtStart ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Asks GitHub once after launch whether a newer Ghostnote build is available.")
                isDefault: root.updateCheck.checkAtStart === true
                onResetRequested: root.updateCheck.checkAtStart = true

                PreferenceSwitch {
                    settingId: "checkUpdatesAtStart"
                    currentIndex: root.updateCheck.checkAtStart ? 1 : 0
                    onActivated: index => root.updateCheck.checkAtStart = (index === 1)
                }
            }

            PreferenceRow {
                prefId: "panelLayout"
                scope: root.scopeWindow
                showReset: false

                RowLayout {
                    objectName: "prefControl-panelLayout"
                    spacing: 8

                    TextButton {
                        objectName: "prefAction-resetPanels"
                        text: qsTr("Put every panel back")
                        enabled: root.commandItem("view.resetPanels") !== null
                        Accessible.name: qsTr("Put every panel back")
                        onClicked: {
                            const item = root.commandItem("view.resetPanels");
                            if (item)
                                item.triggered();
                        }
                    }
                }
            }
        }
    }

    Component {
        id: appearancePage

        ColumnLayout {
            spacing: 6
            PreferenceSegments {
                objectName: "appearanceTabs"
                labels: [qsTr("Theme and colour"), qsTr("Interface"), qsTr("Mixer")]
                currentIndex: root.appearanceTab
                onActivated: index => root.selectAppearanceTab(index)
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.appearanceTab === 0
                spacing: 1
                SectionHeading {
                    title: qsTr("Theme")
                }

                PreferenceRow {
                    prefId: "appearance"
                    scope: root.scopeWindow
                    isDefault: Themes.appearance === "system"
                    onResetRequested: Themes.appearance = "system"

                    PreferenceSegments {
                        objectName: "prefControl-appearance"
                        labels: root.appearances.map(entry => entry.label)
                        currentIndex: Math.max(0, root.appearances.findIndex(entry => entry.id === Themes.appearance))
                        Accessible.name: qsTr("Window appearance")
                        onActivated: index => Themes.appearance = root.appearances[index].id
                    }
                }

                ThemeGallery {
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    Layout.bottomMargin: 6
                    onExplain: (title, description) => {
                        root.helpTitle = title;
                        root.helpBody = description;
                    }
                }

                PreferencePair {
                    PreferenceRow {
                        prefId: "lightTheme"
                        scope: root.scopeWindow
                        isDefault: Themes.lightTheme === root.defaultLightTheme
                        onResetRequested: Themes.lightTheme = root.defaultLightTheme

                        PreferencePicker {
                            objectName: "prefControl-lightTheme"
                            popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                            takesFocus: false
                            model: Themes.lightThemes.map(entry => entry.name)
                            currentIndex: Math.max(0, Themes.lightThemes.findIndex(entry => entry.id === Themes.lightTheme))
                            Accessible.name: qsTr("Light theme")
                            onActivated: index => Themes.lightTheme = Themes.lightThemes[index].id
                        }
                    }

                    PreferenceRow {
                        prefId: "darkTheme"
                        scope: root.scopeWindow
                        isDefault: Themes.darkTheme === root.defaultDarkTheme
                        onResetRequested: Themes.darkTheme = root.defaultDarkTheme

                        PreferencePicker {
                            objectName: "prefControl-darkTheme"
                            popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                            takesFocus: false
                            model: Themes.darkThemes.map(entry => entry.name)
                            currentIndex: Math.max(0, Themes.darkThemes.findIndex(entry => entry.id === Themes.darkTheme))
                            Accessible.name: qsTr("Dark theme")
                            onActivated: index => Themes.darkTheme = Themes.darkThemes[index].id
                        }
                    }
                }

                SectionHeading {
                    title: qsTr("Paper")
                }

                PreferencePair {
                    PreferenceRow {
                        prefId: "lightThemePage"
                        scope: root.scopeWindow
                        isDefault: Themes.lightThemePage.length === 0
                        onResetRequested: Themes.lightThemePage = ""

                        PreferencePicker {
                            objectName: "prefControl-lightThemePage"
                            popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                            takesFocus: false
                            model: root.pageChoices.map(entry => entry.name)
                            currentIndex: Math.max(0, root.pageChoices.findIndex(entry => entry.id === Themes.lightThemePage))
                            Accessible.name: qsTr("Page in light themes")
                            onActivated: index => Themes.lightThemePage = root.pageChoices[index].id
                        }
                    }

                    PreferenceRow {
                        prefId: "darkThemePage"
                        scope: root.scopeWindow
                        isDefault: Themes.darkThemePage.length === 0
                        onResetRequested: Themes.darkThemePage = ""

                        PreferencePicker {
                            objectName: "prefControl-darkThemePage"
                            popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                            takesFocus: false
                            model: root.pageChoices.map(entry => entry.name)
                            currentIndex: Math.max(0, root.pageChoices.findIndex(entry => entry.id === Themes.darkThemePage))
                            Accessible.name: qsTr("Page in dark themes")
                            onActivated: index => Themes.darkThemePage = root.pageChoices[index].id
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Score preview")
                        color: Theme.ink
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                    }
                    IconButton {
                        id: playPreview
                        tip: checked ? qsTr("Pause the preview") : qsTr("Animate the cursor without sound")
                        iconPath: checked ? Icons.pause : Icons.play
                        checkable: true
                        onVisibleChanged: if (!visible) checked = false
                    }
                }
                Rectangle {
                    id: preview
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    implicitHeight: Theme.scaled(105)
                    color: Theme.page
                    border.color: Theme.line
                    radius: Theme.radiusSmall
                    clip: true
                    readonly property real gap: height / 13

                    Repeater {
                        model: 5
                        Rectangle {
                            required property int index
                            x: 14
                            width: preview.width - 28
                            height: 1
                            y: Math.round(preview.height / 2 + (index - 2) * preview.gap)
                            color: Theme.pageStaff
                        }
                    }
                    Repeater {
                        model: 4
                        Item {
                            id: measure
                            required property int index
                            width: (preview.width - 28) / 4
                            x: 14 + index * width
                            height: preview.height
                            Rectangle {
                                y: 4.5 * preview.gap
                                height: 4 * preview.gap
                                width: 1
                                color: Theme.pageInk
                            }
                            PlainLabel {
                                x: 5
                                y: 4
                                text: ["Am", "F", "C", "G"][measure.index]
                                color: Theme.pageInk
                                font.pixelSize: Theme.fontBody
                            }
                            Repeater {
                                model: 4
                                Item {
                                    id: note
                                    required property int index
                                    readonly property int pitch: [5, 3, 1, 3, 7, 5, 3, 2, 4, 2, 0, 2, 6, 4, 2, 4][measure.index * 4 + index]
                                    x: (index + 0.5) * measure.width / 4
                                    y: (4.5 + pitch / 2) * preview.gap
                                    rotation: pitch < 4 ? 180 : 0
                                    Rectangle {
                                        width: 1.3 * preview.gap
                                        height: preview.gap
                                        anchors.centerIn: parent
                                        rotation: -22
                                        radius: height / 2
                                        color: Theme.pageInk
                                    }
                                    Rectangle {
                                        x: 0.6 * preview.gap - width
                                        y: -height
                                        width: 1.3
                                        height: 3.2 * preview.gap
                                        color: Theme.pageInk
                                    }
                                }
                            }
                        }
                    }
                    Rectangle {
                        width: 2
                        height: parent.height - 16
                        y: 8
                        color: Theme.pageAccentInk
                        property real position: 4.5 / 16
                        x: 14 + (preview.width - 28) * position
                        NumberAnimation on position {
                            from: 0
                            to: 1
                            duration: 10000
                            loops: Animation.Infinite
                            running: root.opened && playPreview.visible && playPreview.checked
                        }
                        Rectangle {
                            width: Theme.scaled(22)
                            anchors.horizontalCenter: parent.horizontalCenter
                            height: parent.height
                            color: Theme.pageAccentInk
                            opacity: 0.18
                        }
                    }
                }
                CategoryNote {
                    objectName: "appearanceScopeNote"
                    text: qsTr("For this song, use Layout settings for paper and View ▸ Track for track colours.")
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.appearanceTab === 1
                spacing: 1
                SectionHeading {
                    title: qsTr("Scale and motion")
                }

                PreferenceRow {
                    prefId: "interfaceScale"
                    scope: root.scopeWindow
                    isDefault: root.windowSettings.interfaceScale === 100
                    onResetRequested: root.windowSettings.interfaceScale = 100

                    PreferenceSegments {
                        objectName: "prefControl-interfaceScale"
                        labels: root.scalePercents.map(value => value + " %")
                        currentIndex: Math.max(0, root.scalePercents.indexOf(root.windowSettings.interfaceScale))
                        onActivated: index => root.windowSettings.interfaceScale = root.scalePercents[index]
                    }
                }

                CategoryNote {
                    text: qsTr("Interface transitions follow Ghostnote's standard timings.")
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.appearanceTab === 2
                spacing: 1
                FoldableSection {
                    sectionId: "mixerStyle"
                    title: PreferencesCatalog.sectionTitle("mixerStyle")
                    summary: qsTr("Pan dial, level meter, and channel display")

                    PreferenceRow {
                        prefId: "mixerDial"
                        scope: root.scopeApp
                        isDefault: MixerStyle.dial === 0
                        onResetRequested: MixerStyle.dial = 0

                        PreferenceSegments {
                            objectName: "prefControl-mixerDial"
                            labels: MixerStyle.dials
                            currentIndex: MixerStyle.dial
                            onActivated: index => MixerStyle.dial = index
                        }
                    }

                    PreferenceRow {
                        prefId: "mixerMeter"
                        scope: root.scopeApp
                        isDefault: MixerStyle.meter === 0
                        onResetRequested: MixerStyle.meter = 0

                        PreferenceSegments {
                            objectName: "prefControl-mixerMeter"
                            labels: MixerStyle.meters
                            currentIndex: MixerStyle.meter
                            onActivated: index => MixerStyle.meter = index
                        }
                    }

                    PreferenceRow {
                        prefId: "mixerStereo"
                        scope: root.scopeApp
                        isDefault: MixerStyle.stereo
                        onResetRequested: MixerStyle.stereo = true

                        PreferenceSegments {
                            objectName: "prefControl-mixerStereo"
                            labels: MixerStyle.channels
                            currentIndex: MixerStyle.stereo ? 1 : 0
                            onActivated: index => MixerStyle.stereo = (index === 1)
                        }
                    }
                }
            }

        }
    }

    Component {
        id: editorPage

        ColumnLayout {
            readonly property var keyPresets: KeyMap.presets()
            property string gestureFilter: ""
            readonly property var filteredGestures: {
                const query = gestureFilter.trim().toLowerCase();
                if (query.length === 0)
                    return root.mouseGestures;
                return root.mouseGestures.filter(item =>
                    item.scope.toLowerCase().includes(query)
                    || item.gesture.toLowerCase().includes(query)
                    || item.action.toLowerCase().includes(query)
                    || item.conflict.toLowerCase().includes(query));
            }

            spacing: 1

            SectionHeading {
                title: qsTr("Note entry")
            }

            PreferenceRow {
                prefId: "secondDigit"
                scope: root.scopeWindow
                isDefault: root.windowSettings.secondDigit === 700
                onResetRequested: root.windowSettings.secondDigit = 700

                PreferencePicker {
                    objectName: "prefControl-secondDigit"
                    popupWidthLimit: Theme.scaled(188)
                    takesFocus: false
                    model: root.secondDigitChoices.map(choice => choice.label)
                    currentIndex: Math.max(0, root.secondDigitChoices.findIndex(
                                               choice => choice.value === root.windowSettings.secondDigit))
                    Accessible.name: qsTr("Second digit of a fret")
                    onActivated: index => root.windowSettings.secondDigit = root.secondDigitChoices[index].value
                }
            }

            PreferencePair {
                PreferenceRow {
                    prefId: "insertMode"
                    scope: root.scopeSong
                    isDefault: !root.hasOpenScore || !root.document.insertMode
                    onResetRequested: {
                        if (root.hasOpenScore)
                            root.document.insertMode = false;
                    }

                    PreferenceSegments {
                        objectName: "prefControl-insertMode"
                        enabled: root.hasOpenScore
                        labels: [qsTr("Replace"), qsTr("Insert")]
                        currentIndex: (root.hasOpenScore && root.document.insertMode) ? 1 : 0
                        onActivated: index => {
                            if (root.hasOpenScore)
                                root.document.insertMode = (index === 1);
                        }
                    }
                }

                PreferenceRow {
                    prefId: "extendOnWriteAdvance"
                    scope: root.scopeWindow
                    isDefault: root.windowSettings.extendOnWriteAdvance === false
                    onResetRequested: root.windowSettings.extendOnWriteAdvance = false

                    PreferenceSwitch {
                        settingId: "extendOnWriteAdvance"
                        currentIndex: root.windowSettings.extendOnWriteAdvance ? 1 : 0
                        onActivated: index => root.windowSettings.extendOnWriteAdvance = (index === 1)
                    }
                }

                PreferenceRow {
                    prefId: "showVoiceGaps"
                    scope: root.scopeWindow
                    isDefault: root.windowSettings.showVoiceGaps === true
                    onResetRequested: root.windowSettings.showVoiceGaps = true

                    PreferenceSwitch {
                        settingId: "showVoiceGaps"
                        currentIndex: root.windowSettings.showVoiceGaps ? 1 : 0
                        onActivated: index => root.windowSettings.showVoiceGaps = (index === 1)
                    }
                }

                PreferenceRow {
                    prefId: "fillOnWriteAdvance"
                    scope: root.scopeWindow
                    isDefault: root.windowSettings.fillOnWriteAdvance === false
                    onResetRequested: root.windowSettings.fillOnWriteAdvance = false

                    PreferenceSwitch {
                        settingId: "fillOnWriteAdvance"
                        currentIndex: root.windowSettings.fillOnWriteAdvance ? 1 : 0
                        onActivated: index => root.windowSettings.fillOnWriteAdvance = (index === 1)
                    }
                }

                PreferenceRow {
                    prefId: "notesByClick"
                    scope: root.scopeSession
                    isDefault: !root.notesByClickValue
                    onResetRequested: root.setNotesByClick(false)

                    PreferenceSwitch {
                        settingId: "notesByClick"
                        enabled: root.hasNotesByClickControl
                        currentIndex: root.notesByClickValue ? 1 : 0
                        onActivated: index => root.setNotesByClick(index === 1)
                    }
                }
            }

            CategoryNote {
                text: qsTr("Fill short voices from Edit ▸ Fill with rests or the score's gap marker, and insert or select measures from Edit or the score.")
            }

            SectionHeading {
                title: qsTr("Shortcuts")
            }

            PreferenceRow {
                prefId: "keyPreset"
                title: qsTr("Keyboard shortcut preset")
                scope: root.scopeApp
                valueText: KeyMap.presetLabel(KeyMap.preset)
                helpText: qsTr("Selects the default key set for non-typing window commands.")
                isDefault: KeyMap.preset === "ghostnote"
                onResetRequested: KeyMap.preset = "ghostnote"

                PreferencePicker {
                    objectName: "prefControl-keyPreset"
                    popupWidthLimit: Theme.scaled(180)
                    takesFocus: false
                    model: keyPresets.map(id => KeyMap.presetLabel(id))
                    currentIndex: Math.max(0, keyPresets.indexOf(KeyMap.preset))
                    Accessible.name: qsTr("Keyboard shortcut preset")
                    onActivated: index => KeyMap.preset = keyPresets[index]
                }
            }

            PreferenceRow {
                prefId: "keyboardShortcuts"
                scope: root.scopeApp
                isDefault: {
                    KeyMap.labels;
                    return !KeyMap.anyChosen();
                }
                onResetRequested: KeyMap.restoreAll()

                RowLayout {
                    objectName: "prefControl-keyboardShortcuts"
                    spacing: 8

                    TextButton {
                        objectName: "prefAction-openKeys"
                        text: qsTr("Keys…")
                        Accessible.name: qsTr("Configure individual keyboard shortcuts")
                        onClicked: root.openKeysRequested()
                    }
                }
            }

            FoldableSection {
                sectionId: "mouseGestures"
                title: PreferencesCatalog.sectionTitle("mouseGestures")
                summary: qsTr("Score, tablature, lower panel, and timeline interactions")

                ColumnLayout {
                    objectName: "prefRow-mouseGestures"
                    Layout.fillWidth: true
                    spacing: 8

                    Field {
                        id: gestureFilterField

                        objectName: "prefControl-mouseGestures"
                        Layout.fillWidth: true
                        Layout.maximumWidth: Theme.scaled(320)
                        placeholderText: qsTr("Filter gestures (e.g. wheel, right-click, piano roll)…")
                        Accessible.name: qsTr("Filter mouse gestures")
                        text: gestureFilter
                        onTextChanged: gestureFilter = text
                    }

                    Repeater {
                        model: filteredGestures

                        delegate: Rectangle {
                            required property var modelData

                            objectName: "mouseGesture-" + modelData.id
                            Layout.fillWidth: true
                            implicitHeight: gestureColumn.implicitHeight + 16
                            radius: Theme.radiusCard
                            color: Theme.bar
                            border.color: Theme.line

                            ColumnLayout {
                                id: gestureColumn

                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 4

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    PlainLabel {
                                        Layout.fillWidth: true
                                        text: modelData.gesture
                                        font.pixelSize: Theme.fontBody
                                        font.weight: Font.DemiBold
                                        color: Theme.ink
                                        wrapMode: Text.Wrap
                                    }

                                    Rectangle {
                                        implicitWidth: gestureScopeLabel.implicitWidth + 12
                                        implicitHeight: gestureScopeLabel.implicitHeight + 4
                                        radius: Theme.radiusSmall
                                        color: Theme.hover
                                        border.color: Theme.line

                                        PlainLabel {
                                            id: gestureScopeLabel

                                            anchors.centerIn: parent
                                            text: modelData.scope
                                            font.pixelSize: Theme.fontCaption
                                            color: Theme.inkSoft
                                        }
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: modelData.action
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.ink
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: modelData.conflict.length > 0
                                    text: modelData.conflict
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.inkSoft
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }

                    Label {
                        objectName: "mouseGesturesEmpty"
                        Layout.fillWidth: true
                        visible: filteredGestures.length === 0
                        text: qsTr("No mouse gestures match “%1”.").arg(gestureFilter.trim())
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }

    Component {
        id: scorePage

        ColumnLayout {
            spacing: 1

            CategoryNote {
                objectName: "scoreScopeNote"
                text: qsTr("Window defaults apply across songs. Track display changes all tracks of the current song without editing its saved layout.")
            }

            SectionHeading {
                title: qsTr("View defaults")
            }

            PreferencePair {
                PreferenceRow {
                    prefId: "scoreStyle"
                    scope: root.scopeWindow
                    isDefault: root.windowSettings.scoreStyle === "Bravura"
                    onResetRequested: root.windowSettings.scoreStyle = "Bravura"

                    PreferencePicker {
                        objectName: "prefControl-scoreStyle"
                        popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                        takesFocus: false
                        model: root.scoreStyles.map(entry => entry.name)
                        currentIndex: root.scoreStyles.findIndex(entry => entry.id === root.windowSettings.scoreStyle)
                        Accessible.name: qsTr("Engraving style")
                        onActivated: index => root.windowSettings.scoreStyle = root.scoreStyles[index].id
                    }
                }

                PreferenceRow {
                    prefId: "staffStroke"
                    scope: root.scopeWindow
                    isDefault: root.windowSettings.staffStroke === "auto"
                    onResetRequested: root.windowSettings.staffStroke = "auto"

                    PreferencePicker {
                        objectName: "prefControl-staffStroke"
                        popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                        takesFocus: false
                        model: root.staffStrokes.map(entry => entry.name)
                        currentIndex: root.staffStrokes.findIndex(entry => entry.id === root.windowSettings.staffStroke)
                        Accessible.name: qsTr("Staff lines")
                        onActivated: index => root.windowSettings.staffStroke = root.staffStrokes[index].id
                    }
                }
            }

            FoldableSection {
                sectionId: "symbols"
                title: PreferencesCatalog.sectionTitle("symbols")
                summary: root.currentValueText("symbols")

                SymbolsSettings {
                    id: symbolsSettings

                    objectName: "prefRow-symbols"
                    Layout.fillWidth: true
                    preferences: root.symbolPreferences

                    // A symbol's menu asked for more: its row, once it is made.
                    Connections {
                        target: root

                        function onSymbolRequested(symbol) {
                            Qt.callLater(() => root.ensureVisibleInPage(symbolsSettings.rowOf(symbol)));
                        }
                    }
                }
            }

            PreferenceRow {
                prefId: "continuous"
                title: qsTr("Score layout mode")
                scope: root.scopeWindow
                valueText: root.windowSettings.continuous ? qsTr("Continuous view") : qsTr("Page view")
                helpText: qsTr("Show separate pages or one continuous sheet.")
                isDefault: !root.windowSettings.continuous
                onResetRequested: root.windowSettings.continuous = false

                PreferenceSegments {
                    objectName: "prefControl-continuous"
                    labels: [qsTr("Page view"), qsTr("Continuous view")]
                    currentIndex: root.windowSettings.continuous ? 1 : 0
                    onActivated: index => root.windowSettings.continuous = (index === 1)
                }
            }

            PreferenceRow {
                prefId: "horizontalReading"
                scope: root.scopeWindow
                isDefault: !root.windowSettings.horizontalReading
                onResetRequested: root.windowSettings.horizontalReading = false

                PreferenceSegments {
                    objectName: "prefControl-horizontalReading"
                    labels: [qsTranslate("ScoreOrientationMenu", "Vertical"),
                             qsTranslate("ScoreOrientationMenu", "Horizontal")]
                    currentIndex: root.windowSettings.horizontalReading ? 1 : 0
                    onActivated: index => root.windowSettings.horizontalReading = index === 1
                }
            }

            PreferenceRow {
                prefId: "scoreView"
                scope: root.scopeSong
                isDefault: !root.hasOpenScore || !root.document.hasTablature
                           || (!root.document.mixedViews
                               && root.document.view === ScoreDocument.Both)
                onResetRequested: {
                    if (root.hasOpenScore && root.document.hasTablature)
                        root.document.view = ScoreDocument.Both;
                }

                PreferenceSegments {
                    objectName: "prefControl-scoreView"
                    enabled: root.hasOpenScore && root.document.hasTablature
                    labels: [qsTr("Notation"), qsTr("Tablature"), qsTr("Both")]
                    currentIndex: (!root.hasOpenScore || !root.document.hasTablature
                                   || root.document.mixedViews)
                                  ? -1
                                  : (root.document.view === ScoreDocument.Standard
                                     ? 0
                                     : (root.document.view === ScoreDocument.Tablature ? 1 : 2))
                    onActivated: index => {
                        if (!root.hasOpenScore || !root.document.hasTablature)
                            return;
                        if (index === 0)
                            root.document.view = ScoreDocument.Standard;
                        else if (index === 1)
                            root.document.view = ScoreDocument.Tablature;
                        else
                            root.document.view = ScoreDocument.Both;
                    }
                }
            }

            PreferencePair {
                PreferenceRow {
                    prefId: "dimInactiveVoices"
                    title: qsTr("Inactive voice dimming")
                    scope: root.scopeWindow
                    valueText: root.windowSettings.dimInactiveVoices ? qsTr("Dim inactive voices")
                                                                    : qsTr("Show all voices")
                    helpText: qsTr("Softens notes in voices other than the caret's voice on the score and piano roll.")
                    isDefault: root.windowSettings.dimInactiveVoices === true
                    onResetRequested: root.windowSettings.dimInactiveVoices = true

                    PreferenceSegments {
                        objectName: "prefControl-dimInactiveVoices"
                        labels: [qsTr("Dimmed"), qsTr("Show all")]
                        currentIndex: root.windowSettings.dimInactiveVoices ? 0 : 1
                        onActivated: index => root.windowSettings.dimInactiveVoices = (index === 0)
                    }
                }

                PreferenceRow {
                    prefId: "lowerPanelFullWidth"
                    title: qsTr("Lower panel width")
                    scope: root.scopeWindow
                    valueText: root.windowSettings.lowerPanelFullWidth ? qsTr("Full window")
                                                                      : qsTr("Score width")
                    helpText: qsTr("Extends the lower panel across the entire window width beneath the side panels.")
                    isDefault: !root.windowSettings.lowerPanelFullWidth
                    onResetRequested: root.windowSettings.lowerPanelFullWidth = false

                    PreferenceSegments {
                        objectName: "prefControl-lowerPanelFullWidth"
                        labels: [qsTr("Score width"), qsTr("Full window")]
                        currentIndex: root.windowSettings.lowerPanelFullWidth ? 1 : 0
                        onActivated: index => root.windowSettings.lowerPanelFullWidth = (index === 1)
                    }
                }
            }

            SectionHeading {
                title: qsTr("Guides")
            }

            PreferenceRow {
                prefId: "layoutMarks"
                title: qsTr("Show layout adjustments")
                scope: root.scopeWindow
                valueText: root.windowSettings.layoutMarks ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Draws adjustment indicators and drag handles over modified beats, measures, and breaks.")
                isDefault: !root.windowSettings.layoutMarks
                onResetRequested: root.windowSettings.layoutMarks = false

                PreferenceSwitch {
                    settingId: "layoutMarks"
                    currentIndex: root.windowSettings.layoutMarks ? 1 : 0
                    onActivated: index => root.windowSettings.layoutMarks = (index === 1)
                }
            }

            PreferenceRow {
                prefId: "noteTechniques"
                title: qsTr("Techniques beside the note")
                scope: root.scopeWindow
                valueText: root.windowSettings.noteTechniques ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Shows a bar of techniques, and points to drag on its symbols, at the guitar note you click.")
                isDefault: root.windowSettings.noteTechniques
                onResetRequested: root.windowSettings.noteTechniques = true

                PreferenceSwitch {
                    settingId: "noteTechniques"
                    currentIndex: root.windowSettings.noteTechniques ? 1 : 0
                    onActivated: index => root.windowSettings.noteTechniques = (index === 1)
                }
            }

            CategoryNote {
                text: qsTr("Short-voice gap markers appear automatically when a measure does not add up; inactive voice dimming softens non-active voices.")
            }

            SectionHeading {
                title: qsTr("Zoom")
            }

            PreferenceRow {
                prefId: "zoomFit"
                scope: root.scopeWindow
                isDefault: root.effectiveZoomFit === "page"
                onResetRequested: root.applyZoomFit("page")

                PreferenceSegments {
                    objectName: "prefControl-zoomFit"
                    labels: [qsTr("Fit page"), qsTr("Fit width")]
                    currentIndex: root.effectiveZoomFit === "page"
                                  ? 0
                                  : (root.effectiveZoomFit === "width" ? 1 : -1)
                    onActivated: index => root.applyZoomFit(index === 1 ? "width" : "page")
                }
            }

            PreferenceRow {
                prefId: "scoreZoom"
                scope: root.scopeWindow
                isDefault: root.effectiveZoomFit === "page"
                onResetRequested: root.applyZoomFit("page")

                RowLayout {
                    objectName: "prefControl-scoreZoom"
                    spacing: 8

                    TextButton {
                        objectName: "prefAction-zoomOut"
                        text: qsTr("Zoom out")
                        enabled: root.view !== null && root.hasOpenScore
                                 && root.view.zoom > root.view.minZoom
                        Accessible.name: qsTr("Zoom out")
                        onClicked: {
                            if (root.view)
                                root.view.zoomOut();
                        }
                    }

                    PlainLabel {
                        text: Math.round(root.effectiveZoom * 100) + " %"
                        font: Theme.figuresSmall
                        color: Theme.ink
                    }

                    TextButton {
                        objectName: "prefAction-zoomIn"
                        text: qsTr("Zoom in")
                        enabled: root.view !== null && root.hasOpenScore
                                 && root.view.zoom < root.view.maxZoom
                        Accessible.name: qsTr("Zoom in")
                        onClicked: {
                            if (root.view)
                                root.view.zoomIn();
                        }
                    }
                }
            }
        }
    }

    Component {
        id: playbackPage

        ColumnLayout {
            spacing: 1

            CategoryNote {
                objectName: "playbackScopeNote"
                text: qsTr("Metronome and playback speed apply to the open song; count-in, A–B loop, and follow playback apply to this window session. None of them modify your song or change its saved mix.")
            }

            SectionHeading {
                title: qsTr("Click and count-in")
            }

            PreferencePair {
                PreferenceRow {
                    prefId: "metronome"
                    title: qsTr("Metronome")
                    scope: root.scopeSong
                    valueText: (root.document && root.document.metronome) ? qsTr("On") : qsTr("Off")
                    helpText: qsTr("Plays a steady metronome click along with the open song during playback.")
                    noticeText: root.document === null
                                ? qsTr("Open or start a song to enable the metronome.") : ""
                    isDefault: !root.document || !root.document.metronome
                    onResetRequested: {
                        if (root.document)
                            root.document.metronome = false;
                    }

                    PreferenceSwitch {
                        settingId: "metronome"
                        enabled: root.document !== null
                        currentIndex: (root.document && root.document.metronome) ? 1 : 0
                        onActivated: index => {
                            if (root.document)
                                root.document.metronome = (index === 1);
                        }
                    }
                }

                PreferenceRow {
                    prefId: "countIn"
                    title: qsTr("Count-in")
                    scope: root.scopeSession
                    valueText: root.playback.countIn ? qsTr("On") : qsTr("Off")
                    helpText: qsTr("Plays one measure of metronome clicks before playback begins.")
                    isDefault: !root.playback.countIn
                    onResetRequested: root.playback.countIn = false

                    PreferenceSwitch {
                        settingId: "countIn"
                        currentIndex: root.playback.countIn ? 1 : 0
                        onActivated: index => root.playback.countIn = (index === 1)
                    }
                }
            }

            SectionHeading {
                title: qsTr("Loop and speed")
            }

            PreferenceRow {
                prefId: "playbackLoop"
                scope: root.scopeSession
                isDefault: !root.playback.loopMarked && !root.playback.looping
                noticeText: !root.hasOpenScore
                            ? qsTr("Open a song with measures to mark an A–B loop. Saved loops and Speed trainer live in Sound ▸ Saved loops and the speed popup.")
                            : qsTr("Sound ▸ Saved loops stores passages in the song. Use Playback speed on the command bar to set up Speed trainer.")
                onResetRequested: root.playback.clearLoop()

                TextButton {
                    objectName: "prefControl-playbackLoop"
                    text: ActionLabels.loop(root.playback.loopMarked, root.playback.looping)
                    Accessible.description: ActionLabels.loopHelp(root.playback.loopMarked, root.playback.looping)
                    enabled: root.hasOpenScore
                    Accessible.name: text
                    onClicked: root.playback.markLoop()
                }
            }

            PreferenceRow {
                prefId: "playbackSpeed"
                scope: root.scopeSong
                isDefault: !root.document || root.document.speed === 100
                noticeText: !root.hasOpenScore
                            ? qsTr("Open a song with measures to scale playback speed.") : ""
                onResetRequested: {
                    if (root.document)
                        root.document.speed = 100;
                }

                Stepper {
                    objectName: "prefControl-playbackSpeed"
                    from: 25
                    to: 200
                    stepSize: 5
                    enabled: root.hasOpenScore && root.document !== null
                    value: root.document ? root.document.speed : 100
                    Accessible.name: qsTr("Playback speed")
                    textFromValue: (value, locale) => value + " %"
                    onValueModified: {
                        if (root.document)
                            root.document.speed = value;
                    }
                }
            }

            SectionHeading {
                title: qsTr("Score following and pedal")
            }

            PreferenceRow {
                prefId: "followPlayback"
                title: qsTr("Follow playback")
                scope: root.scopeSession
                valueText: (root.view && root.view.followCursor) ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Scrolls the score automatically so the playing system stays in view.")
                noticeText: root.view === null
                            ? qsTr("Unavailable because no score view is attached.") : ""
                isDefault: !root.view || root.view.followCursor === true
                onResetRequested: {
                    if (root.view)
                        root.view.followCursor = true;
                }

                PreferenceSwitch {
                    settingId: "followPlayback"
                    enabled: root.view !== null
                    currentIndex: (root.view && root.view.followCursor) ? 1 : 0
                    onActivated: index => {
                        if (root.view)
                            root.view.followCursor = (index === 1);
                    }
                }
            }

            PreferenceRow {
                prefId: "midiPedal"
                scope: root.scopeApp
                showReset: false
                noticeText: root.commandItem("sound.pedal") === null
                            ? qsTr("Unavailable outside the main window; open Sound ▸ MIDI pedal… in the window to configure a foot switch.")
                            : ""

                TextButton {
                    objectName: "prefControl-midiPedal"
                    text: qsTr("MIDI pedal…")
                    enabled: root.commandItem("sound.pedal") !== null
                    Accessible.name: qsTr("Open MIDI pedal configuration")
                    onClicked: {
                        const item = root.commandItem("sound.pedal");
                        if (item)
                            item.triggered();
                    }
                }
            }
        }
    }

    Component {
        id: audioPage

        ColumnLayout {
            property bool deviceListChecked: root.playback.outputDevices.length > 0
            readonly property bool chosenDevicePresent: root.playback.outputDeviceName.length === 0
                                                        || root.playback.outputDevices.some(
                                                            dev => dev.type === root.playback.outputDeviceType
                                                                   && dev.name === root.playback.outputDeviceName)
            readonly property bool chosenDeviceMissing: root.playback.outputDeviceName.length > 0
                                                        && deviceListChecked
                                                        && !root.playback.listingOutputDevices
                                                        && !chosenDevicePresent
            readonly property var outputChoices: {
                const choices = [{ type: "", name: "", label: qsTr("System default") }];
                for (const dev of root.playback.outputDevices) {
                    choices.push({
                        type: dev.type,
                        name: dev.name,
                        label: dev.type + " / " + dev.name
                    });
                }
                if (root.playback.outputDeviceName.length > 0 && !chosenDevicePresent) {
                    choices.push({
                        type: root.playback.outputDeviceType,
                        name: root.playback.outputDeviceName,
                        label: root.playback.outputDeviceType + " / " + root.playback.outputDeviceName
                               + " (" + qsTr("unavailable") + ")"
                    });
                }
                return choices;
            }
            readonly property int outputChoiceIndex: Math.max(0, outputChoices.findIndex(
                c => c.type === root.playback.outputDeviceType && c.name === root.playback.outputDeviceName))

            Connections {
                target: root.playback

                function onListingOutputDevicesChanged() {
                    if (!root.playback.listingOutputDevices)
                        deviceListChecked = true;
                }
            }

            spacing: 1

            SectionHeading {
                title: qsTr("Output device and format")
            }

            PreferenceRow {
                prefId: "outputDevice"
                title: qsTr("Audio output device")
                scope: root.scopeApp
                valueText: root.playback.outputDeviceName.length > 0
                           ? root.playback.outputDeviceType + " / " + root.playback.outputDeviceName
                           : qsTr("System default")
                helpText: qsTr("Selects the audio output device used for playback and test tones.")
                noticeWarning: chosenDeviceMissing
                noticeText: chosenDeviceMissing
                            ? qsTr("“%1” is currently unavailable or disconnected. Choose System default or another connected device, or click Refresh after reconnecting it.").arg(root.playback.outputDeviceName)
                            : (deviceListChecked && !root.playback.listingOutputDevices
                               && root.playback.outputDevices.length === 0)
                              ? qsTr("No audio output devices were reported by the driver; playback will try the system default when started.")
                              : ""
                isDefault: root.playback.outputDeviceName.length === 0
                onResetRequested: root.playback.setOutputDevice("", "")

                PreferencePicker {
                    objectName: "prefControl-outputDevice"
                    popupWidthLimit: Theme.scaled(188)
                    takesFocus: false
                    model: outputChoices.map(choice => choice.label)
                    currentIndex: outputChoiceIndex
                    Accessible.name: qsTr("Audio output device")
                    onActivated: index => root.playback.setOutputDevice(outputChoices[index].type,
                                                                        outputChoices[index].name)
                }
                TextButton {
                    objectName: "prefAction-refreshDevices"
                    text: root.playback.listingOutputDevices ? qsTr("Searching…") : qsTr("Refresh")
                    enabled: !root.playback.listingOutputDevices
                    Accessible.name: qsTr("Refresh audio output devices")
                    onClicked: root.playback.listOutputDevices()
                }
            }

            PreferenceRow {
                prefId: "deviceFormat"
                scope: root.scopeApp
                showReset: false
                noticeText: root.playback.deviceDescription.length > 0
                            ? qsTr("Active device format: %1. Offline audio export defaults to 48 kHz and can be changed in the export dialog.").arg(root.playback.deviceDescription)
                            : qsTr("Audio hardware opens lazily on the first Play or test tone so startup stays silent. Sample rate and buffer size come from the active driver; offline audio export defaults to 48 kHz.")

                TextButton {
                    objectName: "prefControl-deviceFormat"
                    text: root.playback.playing ? qsTr("Playing…") : qsTr("Play test tone")
                    enabled: !root.playback.playing
                    Accessible.name: qsTr("Play audio test tone")
                    onClicked: root.playback.playTestTone(440, 1.5)
                }
            }

            SectionHeading {
                title: qsTr("Sound sources")
            }

            TextButton {
                id: libraryButton
                objectName: "browseSoundLibraries"
                checkable: true
                text: checked ? qsTr("Hide sound libraries") : qsTr("Find sound libraries")
            }

            Loader {
                Layout.fillWidth: true
                active: libraryButton.checked
                visible: active
                sourceComponent: SoundLibraries {
                    playback: root.playback
                }
            }

            PreferenceRow {
                prefId: "soundFont"
                title: qsTr("SoundFont")
                scope: root.scopeApp
                valueText: root.playback.loadingSoundFont
                           ? qsTr("Opening…")
                           : root.playback.soundFontName.length > 0
                             ? root.playback.soundFontName
                             : qsTr("Built-in synthesizer")
                helpText: qsTr("Chooses the SoundFont bank used to render melodic and drum tracks.")
                noticeText: root.playback.includedSoundFont.length === 0
                            ? qsTr("“Use included SoundFont” is unavailable because no bundled SoundFont is installed alongside this build; choose a local .sf2/.sf3 file or use the built-in synthesizer.")
                            : ""
                isDefault: root.playback.soundFont === root.playback.includedSoundFont
                onResetRequested: {
                    if (root.playback.includedSoundFont.length > 0)
                        root.playback.setSoundFont(root.playback.includedSoundFont);
                    else
                        root.playback.useBuiltinSound();
                }

                TextButton {
                    objectName: "prefControl-soundFont"
                    text: qsTr("Choose…")
                    enabled: !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Choose SoundFont")
                    onClicked: root.chooseSoundFontRequested()
                }
                TextButton {
                    objectName: "prefAction-useIncludedSoundFont"
                    text: qsTr("Use included")
                    enabled: root.playback.includedSoundFont.length > 0
                             && root.playback.soundFont !== root.playback.includedSoundFont
                             && !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Use included SoundFont")
                    onClicked: root.playback.setSoundFont(root.playback.includedSoundFont)
                }
                TextButton {
                    objectName: "prefAction-useBuiltinSound"
                    text: qsTr("Built-in synth")
                    enabled: (root.playback.soundFont.length > 0
                              || root.playback.guitarSfz.length > 0
                              || root.playback.bassSfz.length > 0)
                             && !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Use built-in synthesizer")
                    onClicked: root.playback.useBuiltinSound()
                }
            }

            PreferenceRow {
                prefId: "guitarSfz"
                title: qsTr("Guitar SFZ instrument")
                scope: root.scopeApp
                valueText: root.playback.guitarSfzName.length > 0
                           ? root.playback.guitarSfzName
                           : qsTr("None")
                helpText: qsTr("Overrides guitar tracks with a dedicated SFZ sample instrument.")
                noticeText: root.playback.includedGuitarSfz.length === 0
                            ? qsTr("“Use included guitar” is unavailable because no bundled guitar SFZ is installed alongside this build; choose a local .sfz file instead.")
                            : ""
                isDefault: root.playback.guitarSfz.length === 0
                onResetRequested: root.playback.clearSfz("guitars")

                TextButton {
                    objectName: "prefControl-guitarSfz"
                    text: qsTr("Choose…")
                    enabled: !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Choose guitar SFZ instrument")
                    onClicked: root.chooseGuitarSfzRequested()
                }
                TextButton {
                    objectName: "prefAction-useIncludedGuitarSfz"
                    text: qsTr("Use included")
                    enabled: root.playback.includedGuitarSfz.length > 0
                             && root.playback.guitarSfz !== root.playback.includedGuitarSfz
                             && !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Use included guitar SFZ")
                    onClicked: root.playback.setSfz("guitars", root.playback.includedGuitarSfz)
                }
            }

            PreferenceRow {
                prefId: "bassSfz"
                title: qsTr("Bass SFZ instrument")
                scope: root.scopeApp
                valueText: root.playback.bassSfzName.length > 0
                           ? root.playback.bassSfzName
                           : qsTr("None")
                helpText: qsTr("Overrides bass tracks with a dedicated SFZ sample instrument.")
                isDefault: root.playback.bassSfz.length === 0
                onResetRequested: root.playback.clearSfz("basses")

                TextButton {
                    objectName: "prefControl-bassSfz"
                    text: qsTr("Choose…")
                    enabled: !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Choose bass SFZ instrument")
                    onClicked: root.chooseBassSfzRequested()
                }
            }

            CategoryNote {
                objectName: "audioErrorNote"
                visible: root.playback.errorMessage.length > 0
                color: Theme.dangerInk
                text: root.playback.errorMessage
            }

            CategoryNote {
                objectName: "audioMixScopeNote"
                text: qsTr("Changing output devices or sound sources updates playback synthesis only and never modifies a song's saved mix.")
            }
        }
    }

    Component {
        id: filesPage

        ColumnLayout {
            spacing: 1

            SectionHeading {
                title: qsTr("Audio export")
            }

            PreferenceRow {
                prefId: "audioFormat"
                scope: root.scopeApp
                isDefault: root.playback.audioFormat === "wav16"
                onResetRequested: root.playback.audioFormat = "wav16"

                PreferencePicker {
                    objectName: "prefControl-audioFormat"
                    popupWidthLimit: Theme.scaled(root.compact ? 146 : 180)
                    takesFocus: false
                    model: root.formats.map(entry => entry.label)
                    currentIndex: Math.max(0, root.formats.findIndex(entry => entry.name === root.playback.audioFormat))
                    Accessible.name: qsTr("Default audio export format")
                    onActivated: index => root.playback.audioFormat = root.formats[index].name
                }
            }

            SectionHeading {
                title: qsTr("Autosave and crash recovery")
            }

            PreferenceRow {
                prefId: "crashRecovery"
                scope: root.scopeApp
                showReset: false
                noticeText: (root.documentSet !== null && root.documentSet.recoveryFolder.length > 0)
                            ? qsTr("Recovery folder: %1. Opening or resetting preferences never deletes recovery files.").arg(root.documentSet.recoveryFolder)
                            : qsTr("Crash recovery is inactive in this session because no recovery folder is configured.")
            }

            SectionHeading {
                title: qsTr("Saving and backups")
            }

            PreferenceRow {
                prefId: "atomicSaving"
                scope: root.scopeApp
                showReset: false
                noticeText: qsTr("Imported scores (.gp, .gpx, .musicxml, .mid) use Save As… to choose a .ghost file; File ▸ Open recent remembers up to 8 recent songs.")
            }
        }
    }

    Component {
        id: advancedPage

        ColumnLayout {
            spacing: 1

            SectionHeading {
                title: qsTr("Performance")
            }

            PreferenceRow {
                prefId: "layoutCache"
                scope: root.scopeApp
                showReset: false
                noticeText: root.hasOpenScore && root.document
                            ? qsTr("Current song: %1, %2%3.")
                                  .arg(qsTr("%n page(s)", "", root.document.pageCount))
                                  .arg(qsTr("%n measure(s)", "", root.document.measureCount))
                                  .arg(root.document.busy ? qsTr(" (updating layout)") : "")
                            : qsTr("Open a song to see live layout activity.")
            }

            PreferenceRow {
                prefId: "audioEngine"
                scope: root.scopeApp
                showReset: false
                noticeText: root.playback.loadingSoundFont
                            ? qsTr("Loading SoundFont or SFZ instrument bank in the background…")
                            : root.playback.deviceDescription.length > 0
                              ? qsTr("Active audio device: %1.").arg(root.playback.deviceDescription)
                              : qsTr("Audio output device stays closed until the first Play or test tone.")
            }

            SectionHeading {
                title: qsTr("Diagnostics")
            }

            PreferenceRow {
                prefId: "graphicsBackend"
                scope: root.scopeApp
                showReset: false
                restartRequired: true
                noticeText: qsTr("Graphics API overrides (such as QSG_RHI_BACKEND or QT_QUICK_BACKEND) take effect only after restarting Ghostnote.")
            }

            PreferenceRow {
                prefId: "buildUpdates"
                scope: root.scopeApp
                showReset: false
                noticeWarning: root.updateCheck.status === "failed"
                noticeText: root.updateCheck.status === "failed"
                            ? root.updateCheck.error
                            : root.updateCheck.status === "unknown-build"
                              ? qsTr("Automatic commit comparison is unavailable because this build lacks commit metadata.")
                              : ""

                TextButton {
                    objectName: "prefControl-buildUpdates"
                    text: root.updateCheck.status === "checking"
                          ? qsTr("Checking…") : qsTr("Check for updates…")
                    enabled: root.updateCheck.status !== "checking"
                    Accessible.name: qsTr("Check for updates")
                    onClicked: {
                        const item = root.commandItem("help.checkUpdates");
                        if (item)
                            item.triggered();
                        else
                            root.updateCheck.check();
                    }
                }
            }

            PreferenceRow {
                prefId: "diagnosticPaths"
                scope: root.scopeApp
                showReset: false
                restartRequired: true
                noticeText: {
                    const rec = (root.documentSet !== null && root.documentSet.recoveryFolder.length > 0)
                                ? root.documentSet.recoveryFolder
                                : qsTr("None (disabled)");
                    const cfg = root.windowSettings.settingsFile.length > 0
                                ? root.windowSettings.settingsFile
                                : qsTr("System application settings");
                    return qsTr("Recovery: %1 · Settings: %2. Launch overrides (--recovery-folder, --window-state) require a restart.")
                        .arg(rec).arg(cfg);
                }
            }
        }
    }
}
