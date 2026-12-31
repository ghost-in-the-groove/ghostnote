// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtCore as Core
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import Ghostnote.App

ApplicationWindow {
    id: window

    /// Files to open at start, each in a tab of its own (from the command line).
    property list<url> initialFiles
    /// The tuner shows (from the command line at start). The panels' layout
    /// holds whether it does (ADR-0421): this follows it, and setting it shows
    /// or hides the tuner.
    property bool showTuner: false
    /// The song panel shows, as `showTuner` is.
    property bool showSongPane: false
    /// Open the caret's measure once the score is laid out (from the command line).
    property bool showMeasure: false
    /// Open the lyrics of the caret's staff once the score is laid out (from
    /// the command line).
    property bool showLyrics: false
    /// Open the volume and pan of the caret's beat once there is a caret
    /// (`--mix`, ADR-0193).
    property bool showMix: false
    /// Open the song's layout settings once there is a caret
    /// (`--layout-settings`, ADR-0153).
    property bool showLayoutSettings: false
    // Open the note effects palette once there is a caret (`--effects`).
    property bool showEffects: false
    /// Open the command palette once the window shows, or once there is a
    /// caret when a file is opened (`--commands`).
    property bool showCommands: false
    /// Open this menu once the window shows (`--menu`): file, edit, view,
    /// layout, sound or help.
    property string showMenu
    /// Open the first track's tuning in the song panel once there is a score
    /// (from the command line).
    property bool showTuning: false
    /// A SoundFont to play through (from the command line).
    property string initialSoundFont
    /// SFZ instruments for the guitars, the basses and the drums (from the
    /// command line).
    property string initialGuitarSfz
    property string initialBassSfz
    property string initialDrumSfz
    /// Whether choices such as the SoundFont are kept for the next start; off
    /// for checks and screenshots.
    property bool rememberSettings: true
    /// Where unsaved songs are copied while the app runs (ADR-0106).
    property string recoveryFolder
    /// A file the window's state is kept in instead of the settings, also
    /// during checks (`--window-state`, ADR-0137).
    property string windowStateFile
    /// The song shown, which the window's commands act on; the others wait
    /// in their tabs (ADR-0160).
    readonly property ScoreDocument score: documents.current
    readonly property bool hasScore: score.pageCount > 0
    /// There is a caret for the commands that act at it.
    readonly property bool atCaret: hasScore && score.caretPage >= 0
    /// Pages or one continuous scroll (ADR-0057): the window's choice, which
    /// every song shown takes.
    property alias continuous: windowState.continuous
    /// A theme to show at start, by id (`--theme`, ADR-0288).
    property string initialTheme
    /// Wide enough for a panel at each side of the score. Narrower, opening
    /// one closes the one at the other side. Declared here, where its signal
    /// shares no bit of QML's mask with a frame signal (ADR-0265).
    readonly property bool roomy: width >= 1120
    /// The marks where the layout is adjusted (ADR-0152), over the pages of
    /// every song shown.
    property alias layoutMarks: windowState.layoutMarks
    /// Panels and dialogs are made before they are asked for (ADR-0494). It has
    /// the place of a property that went: one more would wake the interface
    /// thread every frame (ADR-0265).
    property bool makeAhead: false

    onHasScoreChanged: {
        if (hasScore && showTuning) {
            showTuning = false;
            window.trackPane().openTuning(0);
        }
    }
    property bool closing: false

    // Size the current panel and remember its preference when it moves.
    component SideEdge: MouseArea {
        /// The dock it sizes, with its `held` panel.
        required property Item dock
        /// 1 when dragging it to the right widens the dock, -1 when to the
        /// left.
        required property int grows
        property real pressedAt: 0
        property real widthAtPress: 0

        objectName: dock.objectName + "Edge"
        z: 2
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 5
        visible: dock.panel.length > 0
        hoverEnabled: true
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 2
            height: parent.height
            color: Theme.accent
            visible: parent.containsMouse || parent.pressed || parent.activeFocus
        }
        onDoubleClicked: {
            const entry = panelLayout.panel(dock.held);
            if (entry)
                entry.width = 0;
        }
        cursorShape: Qt.SizeHorCursor
        // A pointer's handle, like the lower panel's top edge, but for the note
        // effects and the tracks in view, which narrow to a strip and the
        // arrows size too (ADR-0477, ADR-0492).
        readonly property bool sight: dock.held === "sight"
        readonly property bool keyed: dock.held === "note-effects" || sight

        activeFocusOnTab: keyed
        Accessible.ignored: !keyed
        Accessible.role: Accessible.Separator
        Accessible.name: sight ? qsTr("Width of the tracks in view") : qsTr("Width of the note effects")
        Accessible.focusable: keyed
        /// The width `event`'s key takes the dock to, 0 for another key.
        function widthAfter(event: var): int {
            const most = panelLayout.sideBudget - (grows > 0 ? rightDock : leftDock).width;
            if (!keyed || event.modifiers !== Qt.NoModifier)
                return 0;
            if (!sight)
                return window.noteEffectsWidthAfter(event.key, most);
            const step = event.key === Qt.Key_Right ? grows : event.key === Qt.Key_Left ? -grows : 0;
            return step === 0 ? 0 : window.sightWidth(dock.width + step * Theme.scaled(16), most, step);
        }
        // Home, which stops the player elsewhere, is the edge's here.
        Keys.onShortcutOverride: event => event.accepted = widthAfter(event) > 0
        Keys.onPressed: event => {
            const next = widthAfter(event);
            if (next > 0) {
                panelLayout.panel(dock.held).width = next;
                event.accepted = true;
            }
        }
        onPressed: mouse => {
            pressedAt = mapToItem(null, mouse.x, mouse.y).x;
            widthAtPress = dock.width;
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return;
            const entry = panelLayout.panel(dock.held);
            if (entry) {
                const delta = grows * (mapToItem(null, mouse.x, mouse.y).x - pressedAt);
                const other = grows > 0 ? rightDock : leftDock;
                const most = panelLayout.sideBudget - other.width;
                entry.width = dock.held === "note-effects"
                        ? window.noteEffectsWidth(widthAtPress + delta, most)
                        : sight ? window.sightWidth(widthAtPress + delta, most, 0)
                        : Math.max(entry.minimumWidth,
                                   Math.min(most, Math.round(widthAtPress + delta)));
            }
        }
    }

    width: 1280
    height: 860
    minimumWidth: 760
    minimumHeight: 480
    visible: true
    title: hasScore ? qsTr("%1 — Ghostnote").arg((score.modified ? "• " : "") + score.title) : "Ghostnote"
    color: Theme.desk
    // The controls are light or dark as the theme is, in its accent: every
    // surface of the window and its popups takes its colours from the theme
    // (ADR-0288).
    Material.theme: Theme.dark ? Material.Dark : Material.Light
    Material.accent: Theme.accent

    // Dresses the shared tool tip: one look and one delay for the whole window.
    ToolTipStyle {}

    Component.onCompleted: {
        const titles = [];
        for (let at = 0; at < menuBar.count; ++at)
            titles.push(menuBar.menuAt(at).title);
        KeyMap.menuTitles = titles;
        KeyMap.remember = rememberSettings;
        MixerStyle.remember = rememberSettings;
        BlockBarState.remember = rememberSettings;
        commandItems = commandsOf(menuBar);
        // What the command line opened stays open over the layout read back;
        // the tuner always starts closed otherwise.
        const songPaneAsked = showSongPane;
        const tunerAsked = showTuner;
        windowState.remember = rememberSettings || windowStateFile.length > 0;
        restoreWindowState();
        if (songPaneAsked)
            panelLayout.song.open = true;
        panelLayout.tuner.open = tunerAsked;
        showSongPane = panelLayout.song.open;
        showTuner = panelLayout.tuner.open;
        lowerLanes.syncWithDocument(score);
        if (initialTheme.length > 0)
            Themes.choose(initialTheme);
        recent.remember = rememberSettings;
        updates.remember = rememberSettings;
        if (rememberSettings && updates.checkAtStart)
            updatesAtStart.start();
        if (initialFiles.length > 0)
            documents.open(initialFiles);
        if (showMenu.length > 0)
            Qt.callLater(commandBar.openMenu, showMenu);
        if (showCommands && initialFiles.length === 0) {
            showCommands = false;
            Qt.callLater(commandPalette.show, "");
        }
        audio.rememberSound = rememberSettings;
        if (initialSoundFont.length > 0 || initialGuitarSfz.length > 0
                || initialBassSfz.length > 0 || initialDrumSfz.length > 0) {
            if (initialSoundFont.length > 0)
                audio.setSoundFont(initialSoundFont);
            if (initialGuitarSfz.length > 0)
                audio.setSfz("guitars", initialGuitarSfz);
            if (initialBassSfz.length > 0)
                audio.setSfz("basses", initialBassSfz);
            if (initialDrumSfz.length > 0)
                audio.setSfz("percussion", initialDrumSfz);
        } else if (rememberSettings) {
            audio.restoreSound();
        }
        const recoverable = documents.recoverable();
        if (recoverable.length > 0) {
            const dialog = made(recoveryDialogLoader);
            if (dialog)
                dialog.offer(recoverable);
        } else if (initialFiles.length === 0) {
            startAsChosen();
        }
    }

    /// Without a file to open: the welcome pane, the song shown last where it
    /// was left, or a new one, as Settings says.
    function startAsChosen() {
        if (windowState.startWith === "new") {
            newSong();
        } else if (windowState.startWith === "last") {
            const last = recent.scores.find(song => song.url.toString() === windowState.lastSong);
            if (!last)
                return;
            lastPlace.measure = windowState.lastMeasure;
            documents.open([last.url]);
        }
    }

    onClosing: close => {
        keyboard.writeField();
        if (closing || !documents.unsaved)
            return;
        close.accepted = false;
        lastPlace.left = [windowState.lastSong, windowState.lastMeasure];
        documents.requestCloseAll();
    }

    /// Closes the song shown, asking first whether to save its changes.
    function closeSong() {
        keyboard.writeField();
        documents.requestClose(documents.currentIndex);
    }

    /// Shows the song in the next tab, from the last back to the first.
    function nextSong() {
        documents.showNext();
    }

    /// Shows the song in the previous tab, from the first round to the last.
    function previousSong() {
        documents.showPrevious();
    }

    /// What `loader` makes, made now if it has not been yet (START-1), or what
    /// is left of it if it is being made ahead (ADR-0494).
    function made(loader: Loader): QtObject {
        loader.asynchronous = false;
        loader.active = true;
        return loader.status === Loader.Ready ? loader.item : null;
    }

    /// The lower panel that shows the piano roll, wherever it is, made now if
    /// it has not been yet (START-1); null while its window is being made.
    function lowerPanel(): LowerPanel {
        const roll = panelLayout.pianoRoll;
        if (roll.detached)
            return panelHosts.rollInWindow;
        return made(window.lowerLoaderAt(roll.place)) as LowerPanel;
    }

    /// The loader of the lower panel docked at edge `place`.
    function lowerLoaderAt(place: string): PanelLoader {
        return place === "left" ? leftLowerLoader : place === "right" ? rightLowerLoader
                                                                      : lowerPanelLoader;
    }

    /// The notes lane of the piano roll, if it has been made.
    function notesLane() {
        const panel = panelHosts.roll;
        return panel ? panel.notesLaneItem : null;
    }

    /// Shows or hides panel `name` (ADR-0421); one docked under the score in
    /// a window too short for it says so, and one folded to its tab unfolds.
    function togglePanel(name: string) {
        const entry = panelLayout.panel(name);
        if (!entry)
            return;
        if (entry.open && entry.docked && entry.place === "bottom" && lowerPanelState.tucked) {
            lowerPanelState.fold(false);
            return;
        }
        const opening = !entry.open;
        panelLayout.toggle(name);
        if (opening && entry.docked && entry.place === "bottom" && !lowerPanelState.roomFor)
            toast.show(qsTr("Make the window taller to show the lower panel."));
    }

    /// A rail button was clicked: its panel shows or hides, and one in a
    /// window of its own comes back to its edge, shown.
    function railClicked(name: string) {
        const entry = panelLayout.panel(name);
        if (entry && entry.detached)
            panelLayout.dock(name);
        else
            togglePanel(name);
    }

    /// Shows the menu of panel `name` by `button`.
    function openPanelMenu(name: string, button: Item) {
        panelMenu.panel = name;
        panelMenu.popup(button, 0, button.height);
    }

    /// Shows or hides lane `lane` of the lower panel; a lane shown shows the
    /// piano roll.
    function toggleLane(lane: string) {
        const on = !lowerLanes.shownLanes.includes(lane);
        lowerLanes.show(lane, on);
        if (on)
            panelLayout.show("piano-roll");
    }

    // What the note effects answer, asked for here: within an item,
    // `palette` is the item's own.
    function noteEffectsWidth(wanted: real, most: real): int {
        return palette.widthFor(wanted, most, true);
    }
    function noteEffectsWidthAfter(key: int, most: real): int {
        return palette.widthAfter(key, most);
    }
    /// How wide a hand that wants `wanted` leaves the tracks in view, or a key
    /// that goes `step` (-1 or 1): never between their strip and the least
    /// their rows need.
    function sightWidth(wanted: real, most: real, step: int): int {
        const entry = panelLayout.sight;
        const least = entry.narrowestOpen;
        if (most < least || (step <= 0 && wanted < (step < 0 ? least : Theme.scaled(170))))
            return entry.minimumWidth;
        return Math.round(Math.max(least, Math.min(most, Theme.scaled(420), wanted)));
    }
    function findSymbol() {
        palette.find();
    }

    /// Where the item of panel `name` goes (the note effects, the song panel
    /// and the tuner are made once and move): its window's slot, or its
    /// edge's.
    function slotFor(name: string): Item {
        const entry = panelLayout.panel(name);
        const host = entry.detached ? panelHosts.slots[name] : null;
        return host ?? (entry.place === "left" ? leftSlot : entry.place === "right" ? rightSlot
                                                                                    : bottomSlot);
    }

    /// The width of the item of panel `name` in slotFor(): at a side its own, not
    /// the one of the panel that hides it.
    function widthOf(name: string): real {
        const entry = panelLayout.panel(name);
        return entry.sideWidth > 0 && !entry.detached ? entry.sideWidth : slotFor(name).width;
    }

    /// Whether the item of panel `name` shows where it is: in its window, or
    /// at its edge while the edge holds it.
    function panelVisible(name: string): bool {
        const entry = panelLayout.panel(name);
        if (entry.detached)
            return slotFor(name).objectName === "panelWindowSlot";
        const dock = entry.place === "left" ? leftDock : entry.place === "right" ? rightDock
                                                                                 : bottomDock;
        return dock.held === name;
    }

    /// The lower panel's tabs docked at `place`, in their order.
    function lowerTabsAt(place: PanelPlace): var {
        return place.panels.filter(name => PanelNames.isLower(name)
                                   && !panelLayout.panel(name).detached);
    }

    /// Takes panel `name` into a window of its own, its title bar at
    /// `centre` (a point on the desktop) when given.
    function detachPanel(name: string, centre) {
        const entry = panelLayout.panel(name);
        if (!entry || entry.detached)
            return;
        if (centre) {
            const kept = entry.windowGeometry;
            const size = kept.width > 0 ? Qt.size(kept.width, kept.height)
                                        : panelLayout.firstSize(name);
            entry.windowGeometry = Qt.rect(Math.round(centre.x - size.width / 2),
                                           Math.round(centre.y - 16), size.width, size.height);
        }
        panelLayout.detach(name);
    }

    /// Where panel `name` goes if dropped at `scenePoint`: at an edge, before
    /// another on its rail or among its tabs, or at its end (`zone`) when it
    /// is only near it; `place` is empty for a window of its own.
    function dropFor(name: string, scenePoint: point): var {
        const onRail = leftPanelRail.dropAt(name, scenePoint) ?? rightPanelRail.dropAt(name, scenePoint);
        if (onRail)
            return onRail;
        for (const place of PanelNames.isLower(name) ? ["bottom", "left", "right"] : []) {
            const tabs = lowerLoaderAt(place).item as LowerPanel;
            const at = tabs ? tabs.tabDropAt(name, scenePoint) : null;
            if (at) {
                const others = panelLayout.place(place).panels.filter(each => each !== name);
                return { place: place, index: at.before.length > 0 ? others.indexOf(at.before) : -1,
                         tabs: tabs, x: at.x };
            }
        }
        const at = content.mapFromItem(null, scenePoint.x, scenePoint.y);
        const zone = at.x < content.width * 0.2 ? "left" : at.x > content.width * 0.8 ? "right"
                   : at.y > content.height * 0.7 ? "bottom" : "window";
        return { place: zone === "window" ? "" : zone, index: -1, zone: zone };
    }

    function clearDrop() {
        dragGhost.panel = "";
        dropZone.zone = "";
        leftPanelRail.clearDrop();
        rightPanelRail.clearDrop();
        for (const place of ["bottom", "left", "right"]) {
            const tabs = lowerLoaderAt(place).item as LowerPanel;
            if (tabs)
                tabs.dropBefore = -1;
        }
    }

    /// Panel `name` is dragged to `scenePoint` by its rail button or its tab,
    /// which follows the pointer; where it would go is marked.
    function panelDragged(name: string, scenePoint: point) {
        clearDrop();
        const at = content.mapFromItem(null, scenePoint.x, scenePoint.y);
        dragGhost.x = at.x + 10;
        dragGhost.y = at.y + 8;
        dragGhost.panel = name;
        leftPanelRail.showDrop(name, scenePoint);
        rightPanelRail.showDrop(name, scenePoint);
        const drop = dropFor(name, scenePoint);
        if (drop.tabs)
            drop.tabs.dropBefore = drop.x;
        dropZone.at = at;
        dropZone.zone = drop.zone ?? "";
    }

    /// Dropped by an edge, the panel docks there; anywhere else, it goes into
    /// a window of its own there.
    function panelDropped(name: string, scenePoint: point) {
        const drop = dropFor(name, scenePoint);
        clearDrop();
        const entry = panelLayout.panel(name);
        if (drop.place.length === 0) {
            const at = content.mapFromItem(null, scenePoint.x, scenePoint.y);
            detachPanel(name, content.mapToGlobal(at.x, at.y));
        } else if (!drop.zone || entry.place !== drop.place || entry.detached) {
            const away = entry.detached;
            panelLayout.moveTo(name, drop.place, drop.index);
            if (away)
                panelLayout.dock(name);
        }
    }

    /// Makes what panel `name` shows the first time it shows (START-1): the
    /// song panel, or the lower panel of `lower`, the loader of the edge or
    /// the window that shows it.
    function makePanel(name: string, lower: PanelLoader) {
        const loaders = {"song": songPaneLoader, "track": trackPaneLoader, "sight": sightPaneLoader};
        const loader = PanelNames.isLower(name) ? lower : loaders[name];
        if (loader)
            made(loader);
    }

    /// Shows the piano roll with the lane of `parameter` of track `track`, at
    /// measure `measure` unless it is -1.
    function showMixLane(track: int, parameter: string, measure: int) {
        score.setCaretTrack(track);
        lowerLanes.show(parameter, true);
        panelLayout.show("piano-roll");
        if (measure >= 0 && panelHosts.rollShown) {
            const panel = window.lowerPanel();
            if (panel)
                Qt.callLater(() => panel.axis.showMeasure(measure));
        }
    }

    function trackPane(): SongPane {
        panelLayout.show("track");
        return made(trackPaneLoader) as SongPane;
    }

    /// Puts the cursor in the name of the caret's track, in its panel.
    function renameTrack() {
        trackPane().renameTrack();
    }

    function chatFile(action: string, format: string) {
        if (action === "open")
            window.openScore();
        else if (action === "save")
            window.saveAs(score, null);
        else if (format === "pdf")
            window.exportPdf();
        else if (format === "musicxml")
            window.exportMusicXml();
        else if (format === "midi")
            window.exportMidi(false, false);
        else if (format === "audio")
            window.exportAudio();
    }

    Loader {
        id: outsideSettings
        active: window.rememberSettings
        sourceComponent: Core.Settings {
            category: "Chat"
            property bool enabled: false
            property list<string> askTools: []
        }
    }
    Loader {
        id: outsideChat
        property list<string> temporaryTools: []
        readonly property list<string> rules: outsideSettings.item ? outsideSettings.item.askTools : temporaryTools
        property bool temporary: false
        active: outsideSettings.item ? outsideSettings.item.enabled : temporary
        sourceComponent: ChatController {
            askTools: outsideChat.rules
            Component.onCompleted: {
                if (!listen(documents, audio)) {
                    toast.show(qsTr("Could not start the private connection."));
                    Qt.callLater(() => {
                        outsideChat.temporary = false;
                        if (outsideSettings.item)
                            outsideSettings.item.enabled = false;
                    });
                }
            }
            onFileRequested: (action, format) => window.chatFile(action, format)
            onOutsideRequest: {
                if (!panelLayout.chat.open || !chatPaneLoader.item?.showOutside) {
                    toast.offer(qsTr("A program is using the score tools."), qsTr("Review"), () => {
                        window.openChat("");
                        Qt.callLater(() => {
                            if (chatPaneLoader.status === Loader.Ready)
                                chatPaneLoader.item.showOutside = true;
                        });
                    });
                }
            }
        }
    }

    function openChat(prompt: string) {
        panelLayout.show("chat");
        Qt.callLater(() => {
            if (chatPaneLoader.status === Loader.Ready)
                chatPaneLoader.item.compose(prompt);
        });
    }

    function runChat(command: string) {
        panelLayout.show("chat");
        Qt.callLater(() => {
            if (chatPaneLoader.status === Loader.Ready)
                chatPaneLoader.item.run(command);
        });
    }

    /// Puts back what other modules own and decide: the panels' layout, the
    /// lanes, the themes and the zoom (ADR-0137, ADR-0406, ADR-0421), then
    /// keeps them in `windowState` as they change. The view's choices live in
    /// `windowState` itself and are bound to it where they show.
    function restoreWindowState() {
        if (windowState.restored) {
            panelLayout.state = windowState.panels;
            lowerLanes.state = windowState.lowerLanes;
            effectChain.view = windowState.lowerEffect;
            rigEditor.view = windowState.lowerRig;
            Themes.lightTheme = windowState.lightTheme;
            Themes.darkTheme = windowState.darkTheme;
            Themes.appearance = windowState.appearance;
            Themes.lightThemePage = windowState.lightThemePage;
            Themes.darkThemePage = windowState.darkThemePage;
            scoreView.fit = windowState.zoomFit;
            if (windowState.zoomFit.length === 0)
                scoreView.putZoom(windowState.zoom);
        }
        windowState.panels = Qt.binding(() => panelLayout.state);
        windowState.lowerLanes = Qt.binding(() => lowerLanes.state);
        windowState.lowerEffect = Qt.binding(() => effectChain.view);
        windowState.lowerRig = Qt.binding(() => rigEditor.view);
        windowState.appearance = Qt.binding(() => Themes.appearance);
        windowState.lightTheme = Qt.binding(() => Themes.lightTheme);
        windowState.darkTheme = Qt.binding(() => Themes.darkTheme);
        windowState.lightThemePage = Qt.binding(() => Themes.lightThemePage);
        windowState.darkThemePage = Qt.binding(() => Themes.darkThemePage);
        windowState.zoomFit = Qt.binding(() => scoreView.fit);
        windowState.zoom = Qt.binding(() => scoreView.zoom);
    }

    // The song panel and the tuner show as the panels' layout has them
    // (ADR-0421), which keeps one at each edge and, in a narrow window, one
    // side only.
    onShowSongPaneChanged: panelLayout.song.open = showSongPane
    onShowTunerChanged: panelLayout.tuner.open = showTuner

    /// Asks for scores to open, each in a tab of its own beside the songs
    /// open (ADR-0160).
    function openScore() {
        openDialog.open();
    }

    /// Opens `files`, each in a tab of its own; one open already is shown.
    function openFiles(files) {
        documents.open(files);
    }

    /// A new song in a tab of its own, or in the empty one shown.
    function newSong() {
        documents.newSong("electric-guitar");
        showSongPane = true;
    }

    /// Shows the song templates (IT-11, IT-12): to choose the one a new song
    /// starts from, or, with `mode` "save", to save the song shown as one.
    function showSongTemplates(mode: string) {
        const dialog = made(songTemplateDialogLoader);
        if (!dialog)
            return;
        documents.offerAsTemplate(dialog.chooser);
        dialog.mode = mode;
        dialog.open();
    }

    /// The menu items that name a command (ADR-0202), whose keys run them.
    property list<AppMenuItem> commandItems

    // Kept off the window, as a property more there would move its signals onto
    // those of each frame (ADR-0265).
    QtObject {
        id: keyboard

        /// The panel's own window that has the keyboard, if one has it.
        property PanelWindow panel: null
        /// Whether a popup in that window has it, which holds the commands' keys.
        readonly property bool inPanelPopup: panel?.popupHasKeyboard ?? false
        /// Whether something typed in that field is not in the song yet.
        readonly property bool typed: panel?.typed ?? windowKeyboard.typed

        /// What is typed in the field that has the keyboard, here or in a
        /// panel's own window, goes into the song as if the field were left: a
        /// key or a press that leaves it the keyboard may take the song as it is.
        function writeField() {
            if (panel)
                panel.writeField();
            else
                windowKeyboard.writeField();
        }
    }

    WindowKeyboard {
        id: windowKeyboard

        overlay: window.Overlay.overlay
        home: scoreView
    }

    /// The items of the menu bar's menus and of their submenus that name a
    /// command, in the menus' order.
    function commandsOf(bar) {
        const found = [];
        const gather = menu => {
            for (let at = 0; at < menu.count; ++at) {
                const item = menu.itemAt(at);
                if (item && item.subMenu)
                    gather(item.subMenu);
                else if (item && (item.command ?? "").length > 0)
                    found.push(item);
            }
        };
        for (let at = 0; at < bar.count; ++at)
            gather(bar.menuAt(at));
        return found;
    }

    /// Runs an edit asked for from a menu and brings the caret into view, as
    /// the keys do.
    function edit(action) {
        action();
        scoreView.reveal();
    }

    /// Lists the layout issues of the pages shown (ADR-0150).
    function showLayoutIssues() {
        const dialog = made(layoutIssuesDialogLoader);
        if (!dialog)
            return;
        dialog.lines = score.layoutIssueList();
        dialog.open();
    }

    /// Takes the caret to layout issue `index` and brings it into view.
    function showLayoutIssue(index: int) {
        layoutIssuesDialogLoader.item?.close();
        edit(() => score.showLayoutIssue(index));
    }

    /// Lists the voices of the tracks shown that do not fill their measure.
    function showMeasureIssues() {
        const dialog = made(measureIssuesDialogLoader);
        if (!dialog)
            return;
        dialog.lines = score.measureIssueList();
        dialog.open();
    }

    /// Takes the caret to measure issue `index`: after the last beat of a
    /// short voice, where typing goes on.
    function showMeasureIssue(index: int) {
        measureIssuesDialogLoader.item?.close();
        edit(() => score.showMeasureIssue(index));
    }

    /// Loops measures `first` to `last` (ADR-0197), from the first time
    /// `first` plays, playback going there; `name` is the loop's, for the
    /// message when those measures are never played.
    function playLoop(name: string, first: int, last: int) {
        const span = score.loopSpan(first, last);
        if (span.length === 2)
            audio.setLoop(span[0], span[1]);
        else
            toast.show(qsTr("The measures of the loop %1 are never played.").arg(name));
    }

    /// Asks a name for the measures to save as a loop: those of the A-B loop
    /// while it plays, as its band on the score shows them, or else the
    /// selected ones. The section the loop starts in, if any, is the name
    /// offered.
    function askLoopName() {
        let first = score.selectionFirst;
        let last = score.selectionLast;
        if (audio.looping) {
            // Every written measure the loop plays: back over a repeat, the
            // ones its ends are in would leave some out.
            const written = score.playedMeasures.writtenMeasuresIn(audio.loopFrom, audio.loopTo);
            first = written.length === 2 ? written[0] : -1;
            last = written.length === 2 ? written[1] : -1;
        } else if (!score.hasSelection) {
            return;
        }
        if (first < 0)
            return;
        const dialog = made(saveLoopDialogLoader);
        if (!dialog)
            return;
        dialog.first = first;
        dialog.last = last;
        const section = score.sectionAt(first);
        dialog.name = section.length > 0
                      ? section : qsTr("Measures %1 to %2").arg(first + 1).arg(last + 1);
        dialog.open();
    }

    /// Saves to the song's own file, or asks where when it has none.
    function save() {
        keyboard.writeField();
        if (score.savesInPlace)
            documents.saveTo(score, score.source);
        else
            saveAs(score);
    }

    /// Asks where to save `document`, suggesting its own file or, before it
    /// has one, its title: the dialog would else keep the name of the song
    /// saved last, and offer to replace that one.
    function saveAs(document) {
        saveDialog.document = document;
        saveDialog.selectedFile = document.exportFile("ghost");
        saveDialog.open();
    }

    /// Asks where to export the score as PDF, suggesting a file beside the song's.
    function exportPdf() {
        pdfDialog.selectedFile = score.exportFile("pdf");
        pdfDialog.open();
    }

    /// Asks where to export the song as MusicXML, to take it to another
    /// notation program.
    function exportMusicXml() {
        musicXmlDialog.selectedFile = score.exportFile("musicxml");
        musicXmlDialog.open();
    }

    /// Asks where to export the song as a MIDI file, as it plays: with
    /// `stringChannels`, each guitar's strings on a channel of their own, as
    /// MIDI guitars send them (ADR-0258); with `asItSounds`, the notes as
    /// playback plays them, for a DAW (ADR-0440), and with both, each string's
    /// bends, slides and vibrato as its channel's pitch bend (ADR-0443).
    function exportMidi(stringChannels, asItSounds) {
        midiDialog.stringChannels = stringChannels;
        midiDialog.asItSounds = asItSounds;
        midiDialog.selectedFile = score.exportFile("mid");
        midiDialog.open();
    }

    /// Asks how to export the song as audio, then where (ADR-0252): the
    /// format, the range, the sample rate, a file a track, the master's chain
    /// and normalising. It renders on a worker through the sound chosen
    /// (ADR-0250): the status bar shows how far it got and stops it.
    function exportAudio() {
        window.made(audioExportDialogLoader).open();
    }

    /// Asks where to write the audio export `choices` describe, in the
    /// format they chose.
    function chooseAudioFile(choices: var, suffix: string) {
        audioDialog.choices = choices;
        audioDialog.suffix = suffix;
        audioDialog.selectedFile = score.exportFile(suffix);
        audioDialog.open();
    }

    /// The format `name` (as AudioController.audioFormat) in a few words.
    function audioFormatName(name: string): string {
        switch (name) {
        case "wav24":
            return qsTr("WAV, 24 bits");
        case "wav32f":
            return qsTr("WAV, 32-bit floats");
        case "flac16":
            return qsTr("FLAC");
        case "flac24":
            return qsTr("FLAC, 24 bits");
        case "mp3":
            return qsTr("MP3");
        case "ogg":
            return qsTr("Ogg Vorbis");
        default:
            return qsTr("WAV");
        }
    }

    // The songs open, a tab each (ADR-0160). A file that does not open says
    // why, and its tab closes again.
    DocumentSet {
        id: documents

        objectName: "documents"
        recoveryFolder: window.recoveryFolder
        onFailed: message => {
            lastPlace.measure = -1;
            toast.show(message);
        }
        onPromptUnsaved: {
            const dialog = made(unsavedDialogLoader);
            if (dialog)
                dialog.open();
        }
        onSavePathRequested: document => saveAs(document)
        onReadyToQuit: {
            // Closing the songs in turn showed others.
            [windowState.lastSong, windowState.lastMeasure] = lastPlace.left;
            window.closing = true;
            window.close();
        }
    }

    // The shown song takes the window's view, and a choice made in the
    // status bar is the window's.
    Binding {
        target: window.score
        property: "continuous"
        value: window.continuous
    }
    // The symbols are drawn as the window's reader chose (ADR-0476).
    Binding {
        target: window.score
        property: "symbolDrawings"
        value: windowState.symbolDrawings
    }
    Binding {
        target: window.score
        property: "playedStrokes"
        value: windowState.playedStrokes
    }
    Binding {
        target: window.score
        property: "measureWidth"
        value: windowState.measureWidth
    }
    // Typing goes into the song shown, at the window's pace.
    Binding {
        target: window.score
        property: "secondDigitTime"
        value: windowState.secondDigit
    }
    // The tracks show in the shown song's colours, as the theme brings them
    // to its surfaces (ADR-0419).
    Binding {
        target: Themes
        property: "songColours"
        value: window.score ? window.score.trackColours : []
    }
    Connections {
        target: window.score

        function onContinuousChanged() {
            window.continuous = window.score.continuous;
        }
    }

    // What each song says, shown or not.
    Instantiator {
        model: documents

        delegate: Connections {
            required property ScoreDocument document

            target: document

            // A song opened or made starts at its top, at the zoom chosen
            // last: by default its page across the view up to the reading
            // zoom. One not shown starts there when it is. Saving keeps the
            // view where it is.
            function onSongReplaced() {
                if (document === window.score) {
                    scoreView.fitSong();
                    scoreView.toTop();
                } else {
                    document.viewCentre = -1;
                }
            }
            // A file opened or saved goes to the top of the recent scores.
            function onSourceChanged() {
                if (document.source.toString().length > 0)
                    recent.add(document.source);
            }
            function onEditFailed(message) {
                toast.show(message);
            }
            function onSaveFinished(file, saved) {
                if (saved) {
                    if (toast.saveTarget === document)
                        toast.shown = false;
                    return;
                }
                // Failed saves emit editFailed with the full path and system
                // diagnostic immediately before saveFinished.
                const diagnostic = toast.message;
                toast.show(qsTr("“%1” was not saved. The song is still open. Choose another name or folder.")
                           .arg(document.title));
                toast.details = [diagnostic];
                toast.saveTarget = document;
                toast.actionText = qsTr("Save as…");
                toast.action = () => {
                    const target = toast.saveTarget;
                    if (target && documents.indexOf(target) >= 0)
                        window.saveAs(target);
                };
            }
            function onImportWarningsChanged() {
                if (document.importWarnings.length === 0)
                    return;
                toast.inform(qsTr("“%1” opened with changes. Review them before saving a copy.")
                             .arg(document.title), document.importWarnings);
                toast.detailText = qsTr("Review changes");
            }
            function onNotice(message) {
                toast.inform(message, []);
            }
            function onReport(message, details) {
                toast.inform(message, details);
            }
        }
    }

    RecentScores {
        id: recent
    }

    // Whether a newer Ghostnote is out (ADR-0192): asked a moment after the
    // window shows, unless turned off, and from the Help menu. News is told
    // once, in the dialog when it is open, else in a notice.
    Updates {
        id: updates

        onChecked: {
            if (updates.tell() && !(updatesDialogLoader.item?.visible ?? false))
                toast.offer(updates.status === "new-release"
                            ? qsTr("Ghostnote %1 is out.").arg(updates.newVersion)
                            : qsTr("Main has %n change(s) this build lacks.", "", updates.changes),
                            qsTr("Details"), () => window.made(updatesDialogLoader).open());
        }
    }
    Timer {
        id: updatesAtStart

        interval: 3000
        onTriggered: updates.check()
    }

    /// Asks GitHub whether a newer Ghostnote is out and shows the answer.
    function checkForUpdates() {
        updates.check();
        made(updatesDialogLoader).open();
    }

    // Where the window was, its panels, zoom, page and view, for the next
    // start (ADR-0137).
    Binding {
        target: Theme
        property: "interfaceScale"
        value: windowState.interfaceScale
    }
    Binding {
        target: Theme
        property: "reduceMotion"
        value: windowState.reduceMotion
    }
    Binding {
        target: Theme
        property: "markChoices"
        value: windowState.scoreMarks
    }
    Binding {
        target: Theme
        property: "caretLook"
        value: windowState.caretLook
    }
    /// The song of a file shown last and its measure, kept for the start that goes
    /// back to it. Read from the song itself: what the window derives from it, and a
    /// Binding with a condition, may still tell of the one before.
    Connections {
        target: documents
        function onCurrentChanged() {
            lastPlace.keep();
        }
    }
    Connections {
        id: lastPlace

        /// The measure the song opened at start goes back to, once it has a caret.
        property int measure: -1
        /// The song shown and its measure as the window was asked to close.
        property var left: []

        function keep() {
            const shown = documents.current;
            if (measure >= 0 || shown.source.toString().length === 0)
                return;
            windowState.lastSong = shown.source.toString();
            if (shown.caretPage >= 0)
                windowState.lastMeasure = shown.caretMeasure;
        }

        target: score
        function onSourceChanged() {
            lastPlace.keep();
        }
        function onCaretChanged() {
            if (lastPlace.measure >= 0 && score.caretPage >= 0) {
                const measure = Math.min(lastPlace.measure, score.measureCount - 1);
                lastPlace.measure = -1;
                score.caretToMeasure(measure);
                scoreView.revealCaret(true);
            }
            lastPlace.keep();
        }
    }

    MixerDialog {
        document: score
        id: mixerDialog

        objectName: "mixerDialog"
        anchors.centerIn: Overlay.overlay
    }

    WindowState {
        id: windowState

        appWindow: window
        settingsFile: window.windowStateFile
    }

    // Where the panels dock, which ones show and which are in a window of
    // their own (ADR-0421), kept with the window's state. Not properties of
    // the window: QML marks the window's signals it is bound to in a mask of
    // 64 bits, and one more signal on the window can share a bit with one the
    // render thread emits each frame, which would then wake the interface
    // thread every frame (the smoke test checks).
    PanelLayout {
        id: panelLayout

        objectName: "panelLayout"
        roomy: window.roomy
        viewWidth: window.width
        hasSong: window.hasScore
        // The note effects measure themselves by their cards: between their
        // strip and their first stop there is no palette.
        noteEffects.minimumWidth: palette.stripWidth
        noteEffects.ownWidth: palette.fullWidth
        noteEffects.narrowestOpen: palette.stops[0]
        sight.minimumWidth: Theme.scaled(68)
        sight.ownWidth: Theme.scaled(296)
        sight.narrowestOpen: Theme.scaled(228)
    }

    // The song panel and the tuner follow the layout (`showSongPane`,
    // `showTuner`), and so does the palette's own `opened`.
    Connections {
        target: panelLayout.song

        function onOpenChanged() {
            window.showSongPane = panelLayout.song.open;
        }
    }
    Connections {
        target: panelLayout.tuner

        function onOpenChanged() {
            window.showTuner = panelLayout.tuner.open;
        }
    }
    Connections {
        target: panelLayout.noteEffects

        function onOpenChanged() {
            palette.opened = panelLayout.noteEffects.open;
        }
    }

    // Where the panels made once (the note effects, the song panel, the
    // tuner) are while in a window of their own, and the lower panel the
    // piano roll shows in (ADR-0421).
    QtObject {
        id: panelHosts

        /// The slot of each panel in a window of its own, by its name.
        property var slots: ({})
        property LowerPanel rollInWindow: null
        /// The lower panel showing the piano roll, wherever it is; null while
        /// none has been made there.
        readonly property LowerPanel roll: panelLayout.pianoRoll.detached
                                           ? rollInWindow
                                           : window.lowerLoaderAt(panelLayout.pianoRoll.place).item as LowerPanel
        /// The piano roll shows.
        readonly property bool rollShown: roll !== null && panelLayout.pianoRoll.open
                                          && (panelLayout.pianoRoll.detached
                                              || panelLayout.pianoRoll.place !== "bottom"
                                              || (lowerPanelState.shown && !lowerPanelState.tucked))

        /// Where panel `name` goes in a window of its own: `slot`, or nothing.
        function take(name: string, slot: Item) {
            const next = Object.assign({}, slots);
            next[name] = slot;
            slots = next;
            if (slot)
                window.makePanel(name, null);
        }
    }

    // The edge under the score (ADR-0265, ADR-0421): whether it shows a
    // panel (View > Piano roll, `--lower-panel`), the height the player gave
    // it and whether it spans the window.
    QtObject {
        id: lowerPanelState

        objectName: "lowerPanelState"

        /// It shows a panel, or would with room and a song; closed, it stays
        /// as its tabs do when folded (ADR-0500).
        readonly property bool open: panelLayout.bottom.open
        /// The panel it shows, or shows when it opens.
        readonly property string tab: panelLayout.bottom.chosen
        property alias height: windowState.lowerPanelHeight
        /// The least height it is open at: its header, its ruler and a lane.
        readonly property int least: Theme.panelRow + Theme.ruler + 56
        /// The height it has while it is not folded.
        readonly property real unfolded: Math.min(Math.max(least, height), content.height - Theme.scoreRoom)
        /// Folded to its tabs (ADR-0488), for the panels that have them.
        property alias folded: windowState.lowerPanelFolded
        readonly property bool tucked: (folded || !open) && PanelNames.isLower(tab)
        /// It slides to its height: a button or a menu changed it, not a hand
        /// on its edge.
        property bool slides: false
        property Timer sliding: Timer {
            interval: 250
            onTriggered: lowerPanelState.slides = false
        }
        /// It spans the window, under the side panels (they end at its top).
        property alias fullWidth: windowState.lowerPanelFullWidth
        /// It takes the score's place, which folds to a line of tablature
        /// over it (ADR-0487, ADR-0488).
        property bool scoreFolded: false
        readonly property bool overScore: scoreFolded && shown && !tucked && PanelNames.isLower(tab)
        /// The score keeps Theme.scoreRoom over it: in a short window it gives
        /// way to the score.
        readonly property bool roomFor: content.height - Theme.scoreRoom >= Theme.panelRow
                                        + Theme.ruler + 56
        /// It is on screen, if only as its tabs: a panel there is a song for,
        /// with room.
        readonly property bool shown: (open || PanelNames.isLower(tab)) && (window.hasScore || panelLayout.panel(tab)?.needsSong === false) && roomFor
        /// It is shown and spans the window: the side panels and the rails
        /// end at its top. Over the folded score it stays between them.
        readonly property bool full: shown && fullWidth && !overScore

        function slide() {
            slides = true;
            sliding.restart();
        }
        function fold(on: bool) {
            if (tucked === on)
                return;
            slide();
            if (on)
                folded = true;
            else
                unfold();
        }
        function unfold() {
            folded = false;
            if (!open)
                panelLayout.bottom.open = true;
        }
        /// All the height, with the score in one line, or the one it had.
        function fill(on: bool) {
            slide();
            scoreFolded = on || tucked;
            unfold();
        }

        /// A hand on its edge leaves it `wanted` high: almost at the top, it
        /// takes the score's place.
        function drag(wanted: int) {
            slides = false;
            unfold();
            scoreFolded = wanted > content.height - Theme.scaled(120);
            if (!scoreFolded)
                height = Math.max(least, Math.min(wanted, content.height - Theme.scoreRoom));
        }
    }
    Connections {
        target: panelLayout

        function onAsked(name: string) {
            if (PanelNames.isLower(name) && lowerPanelState.tab === name)
                lowerPanelState.fold(false);
        }
    }

    // The lower panel's lanes (ADR-0265), kept with the window whether the
    // panel has been made or not.
    LowerLanes {
        id: lowerLanes

        objectName: "laneSet"
    }

    // The chain of effects the Effects tab and Track > Effects edit
    // (ADR-0413), kept with the window whether the panel has been made or
    // not; Main's QtObjects keep it off the window's signals.
    EffectChainEditor {
        id: effectChain
        signal chainRequested()
        signal inspectorRequested()

        objectName: "effectChain"
        document: score

        /// Shows the chain: the Effects panel, wherever it is.
        function show() {
            if (!panelLayout.effects.open)
                window.togglePanel("effects");
        }
        /// Shows effect `effectId` of `track`'s chain open (a door of the
        /// track's card).
        function showEffect(track: int, effectId: int) {
            pinnedTrack = -1;
            score.setCaretTrack(track);
            view = "track:" + effectId;
            current = open;
            show();
            inspectorRequested();
        }
        /// Shows the chain of `track`, the score going to its part.
        function showTrack(track: int) {
            pinnedTrack = -1;
            score.focusTrack(track);
            openId = 0;
            chain = "track";
            show();
        }
        /// Shows the chain of the bus `bus` ("reverb" or "delay"), where the
        /// track's send to it is set, closing any full view.
        function showSend(track: int, bus: string) {
            pinnedTrack = -1;
            score.setCaretTrack(track);
            openId = 0;
            chain = bus;
            show();
            chainRequested();
        }
    }

    // The guitar rig the Rig tab and Track > Rig edit (ADR-0441), kept with
    // the window as the chain is.
    RigEditor {
        id: rigEditor

        objectName: "rigEditor"
        document: score
        // A snapshot picked in place of the song's is heard through it.
        audio: audio

        /// Shows the rig: the Rig panel, wherever it is.
        function show() {
            if (!panelLayout.rig.open)
                window.togglePanel("rig");
        }
    }

    onScoreChanged: lowerLanes.syncWithDocument(score)

    Connections {
        target: score

        function onSongChanged() {
            lowerLanes.syncWithDocument(score);
        }
        function onCaretChanged() {
            lowerLanes.syncWithDocument(score);
        }
    }

    Connections {
        target: window.score
        function onPercussionRequested() {
            if (!panelLayout.instrument.open)
                window.togglePanel("instrument");
        }
    }

    CaretEditor {
        id: caretEditor

        document: score
    }

    // The symbols of the caret's note, for the command that opens their menu.
    NoteSymbols {
        id: noteSymbols

        document: score
    }

    // A foot pedal through MIDI (ADR-0199): its presses play, pause and turn
    // the pages, as Space, Page Down and Page Up do; its values move the macros
    // of the rig at the caret (ADR-0441).
    PedalController {
        id: footPedal

        remember: window.rememberSettings
        document: score
        auditioning: audio.auditioning
        onPressed: action => window.pedalPressed(action)
    }

    /// What a press of the pedal asks for.
    function pedalPressed(action: string) {
        if (!window.hasScore)
            return;
        if (action === "play-pause")
            audio.togglePlayback();
        else if (action === "next-page")
            scoreView.turnPage(1);
        else if (action === "previous-page")
            scoreView.turnPage(-1);
    }

    // The dialogs the welcome pane does not show are made the first time
    // they open, then kept (START-1, ADR-0247). Each is parented to the
    // window's content, as it is when declared in the window.
    Loader {
        id: readingOptionsDialogLoader

        objectName: "readingOptionsDialogLoader"
        active: false
        sourceComponent: ReadingOptionsDialog {
            parent: window.contentItem
            anchors.centerIn: parent
            document: score
        }
    }

    Loader {
        id: pedalDialogLoader

        objectName: "pedalDialogLoader"
        active: false
        sourceComponent: PedalDialog {
            parent: window.contentItem
            anchors.centerIn: parent
            modal: true
            pedal: footPedal
        }
    }

    RecordingController {
        id: recording

        document: score
        onErrorChanged: {
            if (error.length > 0)
                toast.show(error);
        }
    }

    // The meters every display of a level reads, one meter a point
    // (ADR-0413); it reads only while a display shows and the song plays.
    MeterHub {
        id: meterHub

        objectName: "meterHub"
        transport: audio
    }

    AudioController {
        id: audio

        document: score
        recordingController: recording
        clickVolume: windowState.metronomeVolume
        hearEntries: windowState.hearOnEntry && window.rememberSettings
        onErrorMessageChanged: {
            if (errorMessage.length > 0) {
                toast.show(qsTr("Check the audio output and sound source in Settings. Your score is unchanged."));
                toast.details = [errorMessage];
                toast.actionText = qsTr("Audio settings");
                toast.action = () => window.made(preferencesDialogLoader).openPreference("outputDevice");
            }
        }
    }

    /// The lyric sheet over the score (ADR-0480).
    function openLyrics() {
        if (score.caretPage < 0)
            return;
        const pane = made(lyricSheetLoader);
        if (!pane)
            return;
        lyricSheetLoader.shown = true;
        pane.open();
    }
    function toggleLyrics() {
        if (lyricSheetLoader.shown)
            lyricSheetLoader.item.close();
        else
            openLyrics();
    }

    Connections {
        target: score
        enabled: window.showMeasure || window.showLyrics || window.showEffects
                 || window.showCommands || window.showMix || window.showLayoutSettings

        function onCaretChanged() {
            if (score.caretPage < 0) {
                return;
            }
            if (window.showMeasure) {
                window.showMeasure = false;
                scoreView.openMeasurePopupAtCaret();
            }
            if (window.showLyrics) {
                window.showLyrics = false;
                window.openLyrics();
            }
            if (window.showMix) {
                window.showMix = false;
                scoreView.openMixPopupAtCaret();
            }
            if (window.showLayoutSettings) {
                window.showLayoutSettings = false;
                window.made(layoutSettingsDialogLoader).open();
            }
            if (window.showEffects) {
                window.showEffects = false;
                palette.open();
            }
            if (window.showCommands) {
                window.showCommands = false;
                commandPalette.show("");
            }
        }
    }

    FileDialog {
        id: openDialog

        title: qsTr("Open scores")
        fileMode: FileDialog.OpenFiles
        nameFilters: score.nameFilters
        onAccepted: window.openFiles(selectedFiles)
    }

    FileDialog {
        id: soundFontDialog

        title: qsTr("Choose a SoundFont")
        nameFilters: [qsTr("SoundFonts (*.sf2 *.sf3)")]
        onAccepted: audio.setSoundFont(selectedFile)
    }

    FileDialog {
        id: sfzDialog

        /// "guitars", "basses" or "percussion": the tracks the instrument
        /// chosen plays.
        property string tracks: "guitars"

        title: tracks === "guitars" ? qsTr("Choose an SFZ instrument for the guitars")
             : tracks === "basses" ? qsTr("Choose an SFZ instrument for the basses")
                                   : qsTr("Choose an SFZ instrument for the drums")
        nameFilters: [qsTr("SFZ instruments (*.sfz)")]
        onAccepted: audio.setSfz(tracks, selectedFile)
    }

    FileDialog {
        id: saveDialog

        title: qsTr("Save the song")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Ghostnote (*.ghost)")]
        defaultSuffix: "ghost"
        property ScoreDocument document

        onAccepted: {
            const target = document;
            document = null;
            documents.saveTo(target, selectedFile);
        }
        onRejected: {
            const target = document;
            document = null;
            documents.cancelSavePath(target);
        }
    }

    FileDialog {
        id: pdfDialog

        title: qsTr("Export the score as PDF")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("PDF documents (*.pdf)")]
        defaultSuffix: "pdf"
        onAccepted: score.exportPdf(selectedFile)
    }

    FileDialog {
        id: musicXmlDialog

        title: qsTr("Export the song as MusicXML")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("MusicXML (*.musicxml *.xml)"), qsTr("Compressed MusicXML (*.mxl)")]
        defaultSuffix: "musicxml"
        onAccepted: score.exportMusicXml(selectedFile)
    }

    FileDialog {
        id: midiDialog

        property bool stringChannels: false
        property bool asItSounds: false

        title: asItSounds ? (stringChannels
                                 ? qsTr("Export the song as MIDI, as it sounds, a channel a string")
                                 : qsTr("Export the song as MIDI, as it sounds"))
                          : stringChannels ? qsTr("Export the song as MIDI, a channel a string")
                                           : qsTr("Export the song as MIDI")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("MIDI files (*.mid *.midi)")]
        defaultSuffix: "mid"
        onAccepted: score.exportMidi(selectedFile, stringChannels, asItSounds)
    }

    FileDialog {
        id: audioDialog

        /// What the export writes, as the audio export dialog chose it.
        property var choices: ({})
        /// The extension of the format chosen.
        property string suffix: "wav"

        title: qsTr("Export the song as audio")
        fileMode: FileDialog.SaveFile
        // The format chosen; the extension decides when another is typed:
        // lossless WAV or FLAC, or the smaller MP3 and Ogg Vorbis (ADR-0251).
        nameFilters: {
            switch (suffix) {
            case "flac":
                return [qsTr("FLAC audio (*.flac)")];
            case "mp3":
                return [qsTr("MP3 audio (*.mp3)")];
            case "ogg":
                return [qsTr("Ogg Vorbis audio (*.ogg)")];
            default:
                return [qsTr("WAV audio (*.wav)")];
            }
        }
        defaultSuffix: suffix
        onAccepted: audio.exportAudioAs(selectedFile, choices)
    }

    // What an export left out, one line each.
    Loader {
        id: detailsDialogLoader

        objectName: "detailsDialogLoader"
        active: false
        sourceComponent: PlacesDialog {
            objectName: "detailsDialog"
            host: window
            choosable: false
        }
    }

    // The voices that do not fill their measure, one line each: choosing one
    // takes the caret there; Fill with rests fills the short ones of the
    // measure the caret goes to.
    Loader {
        id: measureIssuesDialogLoader

        objectName: "measureIssuesDialogLoader"
        active: false
        sourceComponent: PlacesDialog {
            objectName: "measureIssuesDialog"
            host: window
            title: qsTr("Measures that do not add up")
            onChosen: index => window.showMeasureIssue(index)
        }
    }

    // A name for the measures about to be saved as a loop (ADR-0197).
    Loader {
        id: saveLoopDialogLoader

        objectName: "saveLoopDialogLoader"
        active: false
        sourceComponent: AppDialog {
            id: saveLoopDialog

            property int first: 0
            property int last: 0
            /// The name offered, in the field when the dialog opens.
            property alias name: loopNameField.text

            objectName: "saveLoopDialog"
            parent: window.contentItem
            anchors.centerIn: parent
            width: Math.min(Theme.scaled(324), window.width - 48)
            modal: true
            title: qsTr("Save the loop")
            standardButtons: Dialog.Save | Dialog.Cancel
            onOpened: {
                standardButton(Dialog.Save).enabled = Qt.binding(() => loopNameField.text.trim().length > 0);
                loopNameField.selectAll();
                loopNameField.forceActiveFocus();
            }
            onAccepted: score.saveLoop(loopNameField.text, first, last)

            ColumnLayout {
                width: saveLoopDialog.availableWidth
                spacing: 8

                RowLayout {
                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Name")
                        color: Theme.inkSoft
                    }
                    Field {
                        id: loopNameField

                        objectName: "loopNameField"
                        Layout.preferredWidth: Theme.scaled(174)
                        Accessible.name: qsTr("Name")
                        placeholderText: qsTr("Solo, slow part…")
                        onAccepted: if (text.trim().length > 0) saveLoopDialog.accept()
                    }
                }
                PreviewCard {
                    Layout.fillWidth: true
                    icon: Icons.loop
                    title: loopNameField.text.trim() || "—"
                    detail: qsTr("Measures %1–%2").arg(saveLoopDialog.first + 1).arg(saveLoopDialog.last + 1)
                }
            }
        }
    }

    // What the layout could not keep (ADR-0150), one line each: choosing one
    // takes the caret to it.
    Loader {
        id: layoutIssuesDialogLoader

        objectName: "layoutIssuesDialogLoader"
        active: false
        sourceComponent: PlacesDialog {
            objectName: "layoutIssuesDialog"
            host: window
            title: qsTr("What the layout could not keep")
            onChosen: index => window.showLayoutIssue(index)
        }
    }

    // A new song from a built-in or personal template, and the song shown
    // saved as one (ADR-0439).
    Loader {
        id: songTemplateDialogLoader

        objectName: "songTemplateDialogLoader"
        active: false
        sourceComponent: SongTemplateDialog {
            id: songTemplateDialog

            parent: window.contentItem
            anchors.centerIn: parent
            remember: window.rememberSettings
            onTemplateChosen: templateId => {
                documents.newSongFromTemplate(songTemplateDialog.chooser, templateId);
                window.showSongPane = true;
            }
        }
    }

    Loader {
        id: unsavedDialogLoader

        objectName: "unsavedDialogLoader"
        active: false
        sourceComponent: AppDialog {
            id: unsavedDialog

            objectName: "unsavedDialog"
            parent: window.contentItem
            anchors.centerIn: parent
            // A fixed width: three buttons and a label would size each other.
            width: Math.min(460, window.width - 48)
            modal: true
            title: qsTr("Save the changes?")
            standardButtons: Dialog.Save | Dialog.Discard | Dialog.Cancel
            onAccepted: documents.saveClosing()
            onDiscarded: {
                close();
                // Qt closes a dialog once this handler returns, which would
                // take with it the question about the next song to close: that
                // one is asked afterwards.
                Qt.callLater(() => documents.discardClosing());
            }
            onRejected: documents.cancelClosing()

            PlainLabel {
                width: unsavedDialog.availableWidth
                text: qsTr("Save changes to “%1”? Discarding them cannot be undone.").arg(score.title)
                wrapMode: Text.Wrap
                color: Theme.ink
            }
        }
    }

    // Every command by name, with its keys (ADR-0135): Ctrl+E, as in other
    // tablature editors, or Ctrl+Shift+P.
    CommandPalette {
        id: commandPalette

        onChatRequested: prompt => window.openChat(prompt)

        menus: menuBar
        document: score
        editor: caretEditor
        playback: audio
        view: scoreView
        remember: window.rememberSettings
        top: commandBar.height + 8
        onOpenPreferenceRequested: prefId => window.made(preferencesDialogLoader).openPreference(prefId)
    }

    Loader {
        id: recoveryDialogLoader

        objectName: "recoveryDialogLoader"
        active: false
        sourceComponent: RecoveryDialog {
            objectName: "recoveryDialog"
            parent: window.contentItem
            // Each copy recovered opens in a tab of its own.
            onRecoverRequested: file => {
                if (!documents.recover(file))
                    settled(file, false);
            }
            onDiscardRequested: file => settled(file, documents.discardRecovery(file))

            Connections {
                target: documents

                function onRecoveryFinished(file, recovered) {
                    recoveryDialogLoader.item.settled(file, recovered, !recovered);
                }
            }
        }
    }

    Loader {
        id: aboutDialogLoader

        objectName: "aboutDialogLoader"
        active: false
        sourceComponent: AppDialog {
            id: about

            objectName: "aboutDialog"
            parent: window.contentItem
            anchors.centerIn: parent
            modal: true
            title: qsTr("About Ghostnote")
            standardButtons: Dialog.Close

            // One item, which the dialog takes its size from.
            ColumnLayout {
                spacing: 8

                Logo {
                    Layout.preferredHeight: 40
                    Layout.preferredWidth: 40 * aspect
                    Layout.bottomMargin: 6
                    color: Theme.ink
                    bracketColor: Theme.accentInk
                }
                Label {
                    text: qsTr("Version %1 (alpha)").arg(Qt.application.version)
                    color: Theme.ink
                }
                Label {
                    text: qsTr("Free software under the GNU AGPL 3.0 or later.")
                    color: Theme.inkSoft
                }
                Label {
                    text: qsTr("Music font: Bravura (SIL OFL). Text font: Arimo (SIL OFL).")
                    color: Theme.inkSoft
                }
                // The publisher's ghost beside the copyright (ADR-0227).
                RowLayout {
                    Layout.topMargin: 6
                    spacing: 8

                    PublisherLogo {
                        Layout.preferredHeight: 22
                        Layout.preferredWidth: 22 * aspect
                        color: Theme.ink
                    }
                    Label {
                        text: "© 2026 Ghost in the Groove"
                        color: Theme.inkSoft
                    }
                }
            }
        }
    }

    Loader {
        id: layoutSettingsDialogLoader

        objectName: "layoutSettingsDialogLoader"
        active: false
        sourceComponent: LayoutSettingsDialog {
            parent: window.contentItem
            anchors.centerIn: parent
            document: score
        }
    }

    Loader {
        id: audioExportDialogLoader

        objectName: "audioExportDialogLoader"
        active: false
        sourceComponent: AudioExportDialog {
            parent: window.contentItem
            anchors.centerIn: parent
            document: score
            playback: audio
            onAccepted: window.chooseAudioFile(draft, suffix)
        }
    }

    Loader {
        id: addTrackDialogLoader

        objectName: "addTrackDialogLoader"
        active: false
        sourceComponent: AddTrackDialog {
            // Over the whole window, bars included: a small one has no room to spare.
            // The window's own overlay: the dialog has none until it is in a window.
            parent: window.Overlay.overlay
            anchors.centerIn: parent
            document: score
            playback: audio
            remember: window.rememberSettings
            onSoundFontRequested: soundFontDialog.open()
        }
    }

    function openAddTrackDialog() {
        if (!hasScore)
            return;
        const dialog = made(addTrackDialogLoader);
        if (dialog)
            dialog.open();
    }

    Loader {
        id: keysDialogLoader

        objectName: "keysDialogLoader"
        active: false
        sourceComponent: KeysDialog {
            parent: window.contentItem
            anchors.centerIn: parent
            menus: menuBar
        }
    }

    Loader {
        id: preferencesDialogLoader

        objectName: "preferencesDialogLoader"
        active: false
        sourceComponent: PreferencesDialog {
            // Over the bars too: it asks for all the height there is.
            parent: Overlay.overlay
            anchors.centerIn: parent
            windowSettings: windowState
            updateCheck: updates
            playback: audio
            view: scoreView
            document: score
            documentSet: documents
            tuner: tunerPane.controller
            lanes: lowerLanes
            timeline: songString
            commandItems: window.commandItems
            onOpenKeysRequested: window.made(keysDialogLoader).open()
            onChooseSoundFontRequested: soundFontDialog.open()
            onChooseGuitarSfzRequested: {
                sfzDialog.tracks = "guitars";
                sfzDialog.open();
            }
            onChooseBassSfzRequested: {
                sfzDialog.tracks = "basses";
                sfzDialog.open();
            }
            onChooseDrumSfzRequested: {
                sfzDialog.tracks = "percussion";
                sfzDialog.open();
            }
        }
    }

    Loader {
        id: keyboardGuideLoader

        objectName: "keyboardGuideLoader"
        active: false
        sourceComponent: KeyboardGuide {
            parent: window.contentItem
            anchors.centerIn: parent
            editor: caretEditor
            onChooseKeys: {
                close();
                window.made(keysDialogLoader).open();
            }
        }
    }

    /// Gives the caret's measure the break `kind` (a ScoreDocument.Break), or
    /// lets it fall where the layout puts it when the measure has it already.
    function toggleBreak(kind: int) {
        score.setCaretBreak(score.caretBreak === kind ? ScoreDocument.Auto : kind);
    }

    // Clears the layout adjustments (ADR-0152) of the selected measures or of
    // every measure of the staves shown, saying how many it clears.
    Loader {
        id: clearLayoutDialogLoader

        objectName: "clearLayoutDialogLoader"
        active: false
        sourceComponent: AppDialog {
            id: clearLayoutDialog

            /// The selected measures rather than every measure.
            property bool selected: false
            readonly property var counts: visible ? score.layoutAdjustmentCount(selected) : ({})

            objectName: "clearLayoutDialog"
            parent: window.contentItem
            anchors.centerIn: parent
            width: Math.min(Theme.scaled(360), window.width - 48)
            modal: true
            title: qsTr("Clear layout adjustments")
            standardButtons: Dialog.Ok | Dialog.Cancel
            onAboutToShow: selected = score.hasSelection
            onAccepted: score.clearLayoutAdjustments(selected)

            ColumnLayout {
                width: clearLayoutDialog.availableWidth
                spacing: 12

                SegmentedControl {
                    objectName: "clearLayoutRange"
                    labels: [qsTr("Selected measures"), score.track < 0
                                                         ? qsTr("Every track") : qsTr("This track")]
                    enabledChoices: [score.hasSelection, true]
                    currentIndex: clearLayoutDialog.selected ? 0 : 1
                    onActivated: index => clearLayoutDialog.selected = index === 0
                }
                Label {
                    objectName: "clearLayoutCount"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.ink
                    text: {
                        const counts = clearLayoutDialog.counts;
                        if ((counts.total ?? 0) === 0)
                            return qsTr("There are no layout adjustments to clear here.");
                        const parts = [];
                        if (counts.room > 0)
                            parts.push(qsTr("room before %n beat(s)", "", counts.room));
                        if (counts.spacing > 0)
                            parts.push(qsTr("the spacing of %n measure(s)", "", counts.spacing));
                        if (counts.breaks > 0)
                            parts.push(qsTr("%n break(s)", "", counts.breaks));
                        // A list, whose number no verb has to agree with.
                        return qsTr("This clears the following: %1.").arg(parts.join(", "));
                    }
                }
            }
        }
    }

    Loader {
        id: updatesDialogLoader

        // The check, named here where `updates` is not the dialog's own; not
        // through a property of the window, where a signal bound in QML can
        // make each frame wake the interface thread (ADR-0265).
        readonly property Updates check: updates

        objectName: "updatesDialogLoader"
        active: false
        sourceComponent: UpdatesDialog {
            parent: window.contentItem
            anchors.centerIn: parent
            updates: updatesDialogLoader.check
        }
    }
    // The command bar with the menus and the transport, the song string along
    // its lower edge, and the tool row under it while a score is open.
    header: Item {
        implicitHeight: commandBar.height + (window.hasScore ? toolRow.height : 0)
                        + (songTabs.visible ? songTabs.height : 0)

        CommandBar {
            id: commandBar

            objectName: "commandBar"
            remember: window.rememberSettings
            timelineHeight: songString.implicitHeight + 4
            width: parent.width
            document: score
            playback: audio
            hasScore: window.hasScore
            typed: keyboard.typed
            commandsShown: commandPalette.visible
            onOpenRequested: window.openScore()
            onSaveRequested: window.save()
            onAddTrackRequested: window.openAddTrackDialog()
            onCommandsRequested: commandPalette.show("")
            settingsShown: preferencesDialogLoader.item?.visible ?? false
            onSettingsRequested: window.made(preferencesDialogLoader).open()

            /// Opens the menu named `name`: "file" opens fileMenu.
            function openMenu(name: string) {
                let at = 0;
                while (at < menuBar.count && menuBar.menuAt(at).objectName !== name + "Menu")
                    ++at;
                if (at < menuBar.count)
                    menuBar.itemAt(at).triggered();
            }

            menus: AppMenuBar {
                id: menuBar

                readonly property string songHint: qsTr("Open or start a song first.")
                readonly property string caretHint: window.hasScore ? qsTr("Click a staff to place the caret.") : songHint
                readonly property string selectionHint: window.hasScore ? qsTr("Select some measures first.") : songHint
                /// The caret's track, also with several in sight, as the document lists it.
                readonly property int trackIndex: score.multiTrack ? score.caretTrack : score.track
                readonly property var track: score.tracks[trackIndex] ?? ({})
                readonly property ChannelMix hand: ChannelMix {
                    document: score
                    channel: menuBar.trackIndex
                }
                /// How Export as MIDI writes the song, till the window closes.
                property bool midiSounds: false
                property bool midiStrings: false

                drawings: MenuPreviews {
                    score: window.score
                    playback: audio
                    view: scoreView
                    layout: panelLayout
                    lower: lowerPanelState
                    lanes: lowerLanes
                    chain: effectChain
                    rig: rigEditor
                    songs: documents
                    recentScores: recent
                    bar: menuBar
                    hasScore: window.hasScore
                    atCaret: window.atCaret
                    formatName: window.audioFormatName(audio.audioFormat)
                }
                AppMenu {
                    objectName: "fileMenu"
                    title: qsTr("&File")
                    bar: menuBar

                    AppMenuItem {
                        command: "file.new"
                        text: qsTr("New song")
                        onTriggered: window.newSong()
                    }
                    AppMenuItem {
                        command: "file.newFromTemplate"
                        text: qsTr("New from template…")
                        onTriggered: window.showSongTemplates("choose")
                    }
                    AppMenuItem {
                        command: "file.open"
                        text: qsTr("Open…")
                        onTriggered: window.openScore()
                    }
                    AppMenu {
                        id: recentMenu

                        objectName: "recentMenu"
                        title: qsTr("Open recent")
                        disabledReason: qsTr("No recent songs yet.")
                        enabled: recent.scores.length > 0

                        Instantiator {
                            model: recent.scores

                            delegate: AppMenuItem {
                                required property var modelData

                                scene: "recent"
                                text: modelData.name
                                onTriggered: window.openFiles([modelData.url])
                            }
                            onObjectAdded: (index, object) => recentMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => recentMenu.removeItem(object)
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            scene: "recent.clear"
                            text: qsTr("Clear the list")
                            onTriggered: recent.clear()
                        }
                    }
                    AppMenuHeading { title: qsTr("Save") }
                    AppMenuItem {
                        command: "file.save"
                        text: qsTr("Save")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("All changes have been saved.")
                        enabled: window.hasScore && (score.modified || !score.savesInPlace
                                                     || keyboard.typed)
                        onTriggered: window.save()
                    }
                    AppMenuItem {
                        command: "file.saveAs"
                        text: qsTr("Save as…")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: window.saveAs(score, null)
                    }
                    AppMenuItem {
                        command: "file.saveAsTemplate"
                        text: qsTr("Save as template…")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: window.showSongTemplates("save")
                    }
                    AppMenu {
                        objectName: "exportMenu"
                        title: qsTr("Export")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        AppMenuHeading { title: qsTr("Score") }
                        AppMenuItem {
                            command: "file.exportPdf"
                            // The score as shown, on A4 pages (ADR-0074).
                            text: qsTr("Export as PDF…")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.exportPdf()
                        }
                        AppMenuItem {
                            command: "file.exportMusicXml"
                            text: qsTr("Export as MusicXML…")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.exportMusicXml()
                        }
                        AppMenuHeading { title: "MIDI" }
                        // One row and two switches for the four commands, which
                        // the keys and the palette still name one by one.
                        AppMenuItem {
                            objectName: "exportMidiRow"
                            draws: true
                            text: qsTr("Export as MIDI…")
                            onTriggered: window.exportMidi(menuBar.midiStrings, menuBar.midiSounds)
                        }
                        MenuAct {
                            objectName: "midiSoundsRow"
                            draws: true
                            turns: true
                            text: qsTr("As it sounds")
                            chosen: menuBar.midiSounds
                            onTurned: menuBar.midiSounds = !menuBar.midiSounds
                        }
                        MenuAct {
                            objectName: "midiStringsRow"
                            draws: true
                            turns: true
                            text: qsTr("A channel a string")
                            chosen: menuBar.midiStrings
                            onTurned: menuBar.midiStrings = !menuBar.midiStrings
                        }
                        AppMenuItem {
                            listed: false
                            command: "file.exportMidi"
                            text: qsTr("Export as MIDI…")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.exportMidi(false, false)
                        }
                        AppMenuItem {
                            listed: false
                            command: "file.exportMidiStrings"
                            // Each guitar's strings on a channel of their own,
                            // bends and slides as pitch bend (ADR-0258).
                            text: qsTr("Export as MIDI, a channel a string…")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.exportMidi(true, false)
                        }
                        AppMenuItem {
                            listed: false
                            command: "file.exportMidiAsItSounds"
                            // What playback plays, for a DAW: articulations,
                            // ornaments, strums and each note's own velocity and
                            // timing in the notes (ADR-0440).
                            text: qsTr("Export as MIDI, as it sounds…")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.exportMidi(false, true)
                        }
                        AppMenuItem {
                            listed: false
                            command: "file.exportMidiAsItSoundsStrings"
                            // Both: what playback plays, each string on a
                            // channel of its own with its bends (ADR-0443).
                            text: qsTr("Export as MIDI, as it sounds, a channel a string…")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.exportMidi(true, true)
                        }
                        AppMenuHeading { title: qsTr("Audio") }
                        AppMenuItem {
                            command: "file.exportAudioNow"
                            // Simple first (ADR-0252): the whole song beside its
                            // file, as the mixer has it, in the format chosen last.
                            // One at a time: the status bar stops the one rendered.
                            text: qsTr("Export as audio (%1)").arg(window.audioFormatName(audio.audioFormat))
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Wait for the current export or stop it.")
                            enabled: window.hasScore && !documents.audioExporter
                            onTriggered: audio.exportAudioNow()
                        }
                        AppMenuItem {
                            command: "file.exportAudio"
                            // In depth: a range, the rate, stems, the master's
                            // chain, normalising.
                            text: qsTr("Export as audio…")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Wait for the current export or stop it.")
                            enabled: window.hasScore && !documents.audioExporter
                            onTriggered: window.exportAudio()
                        }
                    }
                    AppMenuHeading { title: qsTr("Open songs") }
                    AppMenuItem {
                        objectName: "nextSongItem"
                        command: "view.nextSong"
                        text: qsTr("Next song")
                        disabledReason: qsTr("Open another song first.")
                        enabled: documents.count > 1
                        onTriggered: window.nextSong()
                    }
                    AppMenuItem {
                        objectName: "previousSongItem"
                        command: "view.previousSong"
                        text: qsTr("Previous song")
                        disabledReason: qsTr("Open another song first.")
                        enabled: documents.count > 1
                        onTriggered: window.previousSong()
                    }
                    AppMenuItem {
                        objectName: "closeSongItem"
                        command: "file.close"
                        text: qsTr("Close song")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore || documents.count > 1
                        onTriggered: window.closeSong()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "file.quit"
                        text: qsTr("Quit")
                        onTriggered: window.close()
                    }
                }

                AppMenu {
                    objectName: "editMenu"
                    title: qsTr("&Edit")
                    bar: menuBar

                    AppMenuItem {
                        command: "edit.undo"
                        text: score.canUndo ? qsTr("Undo %1").arg(score.undoName) : qsTr("Undo")
                        disabledReason: qsTr("Nothing to undo.")
                        enabled: score.canUndo
                        onTriggered: score.undo()
                    }
                    AppMenuItem {
                        command: "edit.redo"
                        text: score.canRedo ? qsTr("Redo %1").arg(score.redoName) : qsTr("Redo")
                        disabledReason: qsTr("Nothing to redo.")
                        enabled: score.canRedo
                        onTriggered: score.redo()
                    }
                    AppMenuHeading { title: qsTr("Copy and paste") }
                    AppMenuItem {
                        command: "edit.copy"
                        text: qsTr("Copy the measures")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: score.copy()
                    }
                    AppMenuItem {
                        command: "edit.paste"
                        text: qsTr("Paste over")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Copy measures or notes first.")
                        enabled: window.hasScore && score.canPaste
                        onTriggered: window.edit(() => score.paste(false))
                    }
                    AppMenuItem {
                        command: "edit.pasteAsNew"
                        text: qsTr("Paste as new measures")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Copy measures or notes first.")
                        enabled: window.hasScore && score.canPaste
                        onTriggered: window.edit(() => score.paste(true))
                    }
                    AppMenuItem {
                        command: "edit.pasteTablature"
                        // Text tablature from another program, read as a song of its
                        // own (ADR-0209, ADR-0255).
                        text: qsTr("Paste tablature")
                        onTriggered: documents.pasteTablature()
                    }
                    AppMenuItem {
                        command: "edit.readingOptions"
                        // What the text tablature the song was read from is
                        // read with instead of guessing (ADR-0256).
                        text: qsTr("Reading options…")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Open a text tablature to change its reading options.")
                        enabled: window.hasScore && score.readable
                        onTriggered: window.made(readingOptionsDialogLoader).open()
                    }
                    AppMenuItem {
                        command: "edit.selectAll"
                        text: qsTr("Select every measure")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: score.selectAll()
                    }
                    AppMenuHeading { title: qsTr("While writing") }
                    MenuAct {
                        turns: true
                        objectName: "insertModeItem"
                        command: "edit.insertMode"
                        text: qsTr("Insert mode")
                        readonly property string paletteWords: "replace overwrite insert beat sustituir reemplazar insertar pulso"
                        readonly property string paletteNote: score.insertMode
                            ? qsTr("Switch to Replace to edit the current beat")
                            : qsTr("Insert a beat before the current beat")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: window.hasScore && score.insertMode
                        onTurned: score.insertMode = !score.insertMode
                    }
                    MenuAct {
                        objectName: "hearDragItem"
                        turns: true
                        text: qsTr("Hear notes while dragging")
                        chosen: scoreView.hearDrag
                        onTurned: scoreView.hearDrag = !scoreView.hearDrag
                    }
                    // How long a second digit makes one fret with the first is
                    // chosen in Settings; its commands keep their keys.
                    MenuAct {
                        listed: false
                        command: "edit.secondDigitShort"
                        text: qsTr("Within 0.7 seconds")
                        chosen: windowState.secondDigit === 700
                        onTurned: windowState.secondDigit = 700
                    }
                    MenuAct {
                        listed: false
                        command: "edit.secondDigitLong"
                        text: qsTr("Within 1.5 seconds")
                        chosen: windowState.secondDigit === 1500
                        onTurned: windowState.secondDigit = 1500
                    }
                    MenuAct {
                        listed: false
                        command: "edit.secondDigitUntilKey"
                        text: qsTr("Until another key")
                        chosen: windowState.secondDigit === 0
                        onTurned: windowState.secondDigit = 0
                    }
                    AppMenuHeading { title: qsTr("Program") }
                    AppMenuItem {
                        objectName: "keysItem"
                        command: "edit.keys"
                        text: qsTr("Keys…")
                        onTriggered: window.made(keysDialogLoader).open()
                    }
                    AppMenuItem {
                        objectName: "preferencesItem"
                        command: "edit.preferences"
                        text: qsTr("Settings…")
                        readonly property string paletteWords: qsTr("preferences options")
                        onTriggered: window.made(preferencesDialogLoader).open()
                    }
                }

                AppMenu {
                    objectName: "viewMenu"
                    title: qsTr("&View")
                    bar: menuBar

                    // Each track shows its own way, chosen in its panel
                    // (ADR-0418); these set every track at once, and show
                    // which while the tracks agree.
                    MenuAct {
                        id: notationRow

                        listed: false
                        command: "view.notation"
                        text: qsTr("Every Track as Notation")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: window.hasScore && (!score.hasTablature
                                                    || !score.mixedViews
                                                       && score.view === ScoreDocument.Standard)
                        onTurned: score.view = ScoreDocument.Standard
                    }
                    MenuAct {
                        id: tablatureRow

                        listed: false
                        command: "view.tablature"
                        text: qsTr("Every Track as Tablature")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("This song has no tablature.")
                        enabled: window.hasScore && score.hasTablature
                        chosen: enabled && !score.mixedViews && score.view === ScoreDocument.Tablature
                        onTurned: score.view = ScoreDocument.Tablature
                    }
                    MenuAct {
                        id: bothRow

                        listed: false
                        command: "view.both"
                        text: qsTr("Every Track as Notation and Tablature")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("This song has no tablature.")
                        enabled: window.hasScore && score.hasTablature
                        chosen: enabled && !score.mixedViews && score.view === ScoreDocument.Both
                        onTurned: score.view = ScoreDocument.Both
                    }
                    MenuTiles {
                        objectName: "viewTiles"
                        title: qsTr("Every track in")
                        rows: [notationRow, tablatureRow, bothRow]
                        tiles: [{ name: qsTr("Notation"), icon: Icons.notation }, { name: qsTr("Tablature"), icon: Icons.tablature },
                                { name: qsTr("Both"), icon: Icons.both }]
                    }
                    // Pages or one strip, down or across: two commands each in
                    // the keys, four pictures here.
                    MenuAct {
                        listed: false
                        command: "view.page"
                        text: qsTr("Page view")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: window.hasScore && !window.continuous
                        onTurned: window.continuous = false
                    }
                    MenuAct {
                        listed: false
                        command: "view.continuous"
                        text: qsTr("Continuous view")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: window.hasScore && window.continuous
                        onTurned: window.continuous = true
                    }
                    MenuAct {
                        listed: false
                        command: "view.verticalReading"
                        text: qsTranslate("ScoreOrientationMenu", "Vertical reading direction")
                        enabled: window.hasScore
                        disabledReason: menuBar.songHint
                        chosen: !scoreView.horizontal
                        onTurned: scoreView.readHorizontally(false)
                    }
                    MenuAct {
                        listed: false
                        command: "view.horizontalReading"
                        text: qsTranslate("ScoreOrientationMenu", "Horizontal reading direction")
                        enabled: window.hasScore
                        disabledReason: menuBar.songHint
                        chosen: scoreView.horizontal
                        onTurned: scoreView.readHorizontally(true)
                    }
                    MenuTiles {
                        objectName: "flowTiles"
                        scene: "flow"
                        draws: true
                        title: qsTr("Pages")
                        enabled: window.hasScore
                        disabledReason: menuBar.songHint
                        tiles: [{ name: qsTr("Down"), icon: Icons.pageView }, { name: qsTr("Across"), icon: Icons.pagesAcross },
                                { name: qsTr("Continuous"), icon: Icons.continuousView }, { name: qsTr("Strip"), icon: Icons.continuousAcross }]
                        current: (window.continuous ? 2 : 0) + (scoreView.horizontal ? 1 : 0)
                        stays: true
                        onPicked: index => {
                            window.continuous = index > 1;
                            scoreView.readHorizontally(index % 2 === 1);
                        }
                    }
                    MenuAct {
                        id: zoomInRow

                        listed: false
                        command: "view.zoomIn"
                        text: qsTr("Zoom in")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("The zoom limit has been reached.")
                        enabled: window.hasScore && scoreView.zoom < scoreView.maxZoom
                        onTurned: scoreView.zoomIn()
                    }
                    MenuAct {
                        id: zoomOutRow

                        listed: false
                        command: "view.zoomOut"
                        text: qsTr("Zoom out")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("The zoom limit has been reached.")
                        enabled: window.hasScore && scoreView.zoom > scoreView.minZoom
                        onTurned: scoreView.zoomOut()
                    }
                    MenuStepper {
                        objectName: "zoomStepper"
                        scene: "zoom"
                        text: qsTr("Zoom")
                        enabled: window.hasScore
                        disabledReason: menuBar.songHint
                        less: zoomOutRow
                        more: zoomInRow
                        value: Math.round(scoreView.zoom * 100) + " %"
                    }
                    AppMenuItem {
                        command: "view.fitWidth"
                        text: qsTr("Fit the page width")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: scoreView.fitWidth()
                    }
                    AppMenuHeading { title: qsTr("In the score") }
                    MenuAct {
                        turns: true
                        objectName: "allTracksMenuItem"
                        command: "view.allTracks"
                        text: qsTr("All tracks")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Add a second track first.")
                        enabled: window.hasScore && score.trackNames.length > 1
                        chosen: window.hasScore && score.multiTrack
                        onTurned: score.multiTrack = !score.multiTrack
                    }
                    MenuAct {
                        turns: true
                        objectName: "allVoicesItem"
                        command: "view.allVoices"
                        text: qsTr("Show all voices")
                        chosen: !windowState.dimInactiveVoices
                        onTurned: windowState.dimInactiveVoices = !windowState.dimInactiveVoices
                    }
                    MenuAct {
                        turns: true
                        objectName: "voiceColoursItem"
                        command: "view.voiceColours"
                        text: qsTr("A colour for each voice")
                        disabledReason: qsTr("Turn on Show all voices first.")
                        enabled: !windowState.dimInactiveVoices
                        chosen: windowState.voiceColours
                        onTurned: windowState.voiceColours = !windowState.voiceColours
                    }
                    MenuAct {
                        turns: true
                        objectName: "noteTechniquesItem"
                        command: "view.noteTechniques"
                        text: qsTr("Techniques beside the note")
                        chosen: windowState.noteTechniques
                        onTurned: windowState.noteTechniques = !windowState.noteTechniques
                    }
                    PanelAct {
                        id: noteEffectsRow

                        layout: panelLayout
                        panel: "note-effects"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: sightRow

                        layout: panelLayout
                        panel: "sight"
                        readonly property string paletteWords: "tracks show hide eye visible pistas mostrar ocultar ojo"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: songRow

                        layout: panelLayout
                        panel: "song"
                        readonly property string paletteWords: "song title artist credits tempo canción título artista créditos"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: trackRow

                        layout: panelLayout
                        panel: "track"
                        readonly property string paletteWords: "track instrument tuning capo mix effects pista instrumento afinación cejilla mezcla efectos"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: chatRow

                        layout: panelLayout
                        panel: "chat"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: tunerRow

                        layout: panelLayout
                        panel: "tuner"
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: tracksRow

                        objectName: "tracksTabMenuItem"
                        layout: panelLayout
                        panel: "tracks"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: rollRow

                        layout: panelLayout
                        panel: "piano-roll"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: instrumentRow

                        objectName: "instrumentTabMenuItem"
                        layout: panelLayout
                        panel: "instrument"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: rigRow

                        objectName: "rigTabMenuItem"
                        layout: panelLayout
                        panel: "rig"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    PanelAct {
                        id: effectsRow

                        objectName: "effectsTabMenuItem"
                        layout: panelLayout
                        panel: "effects"
                        disabledReason: menuBar.songHint
                        onTurned: window.togglePanel(panel)
                    }
                    MenuTiles {
                        cells: true
                        objectName: "panelCells"
                        title: qsTr("Panels")
                        rows: [noteEffectsRow, sightRow, songRow, trackRow, tunerRow, chatRow, tracksRow, rollRow,
                               instrumentRow, rigRow, effectsRow]
                        tiles: ["note-effects", "sight", "song", "track", "tuner", "chat", "tracks", "piano-roll",
                                "instrument", "rig", "effects"].map(name => ({ tab: PanelNames.kind(name) }))
                    }
                    // Where each panel docks, and its window (ADR-0421).
                    AppMenu {
                        id: panelsMenu

                        objectName: "panelsMenu"
                        title: qsTr("Place the panels")

                        Instantiator {
                            model: panelLayout.names

                            delegate: MenuPlace {
                                required property string modelData

                                layout: panelLayout
                                panel: modelData
                            }
                            onObjectAdded: (index, object) => panelsMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => panelsMenu.removeItem(object)
                        }
                        AppMenuSeparator {}
                        MenuAct {
                            objectName: "panelsResetItem"
                            command: "view.resetPanels"
                            text: qsTr("Put every panel back")
                            onTurned: panelLayout.reset()
                        }
                    }
                    // The lower panel: the room it takes, and the piano roll's
                    // view and lanes (ADR-0265).
                    AppMenu {
                        id: lowerPanelMenu

                        objectName: "lowerPanelMenu"
                        title: qsTr("Lower panel")

                        MenuAct {
                            turns: true
                            objectName: "lowerPanelFoldMenuItem"
                            command: "view.lowerPanelFold"
                            text: qsTr("Fold the lower panel")
                            disabledReason: qsTr("Show a panel under the score first.")
                            enabled: lowerPanelState.shown && PanelNames.isLower(lowerPanelState.tab)
                            chosen: lowerPanelState.tucked
                            onTurned: lowerPanelState.fold(!lowerPanelState.tucked)
                        }
                        MenuAct {
                            turns: true
                            objectName: "lowerPanelFullHeightMenuItem"
                            command: "view.lowerPanelFullHeight"
                            text: qsTr("Lower panel at full height")
                            disabledReason: qsTr("Show a panel under the score first.")
                            enabled: lowerPanelState.shown && PanelNames.isLower(lowerPanelState.tab)
                            chosen: lowerPanelState.overScore
                            onTurned: lowerPanelState.fill(!lowerPanelState.overScore)
                        }
                        MenuAct {
                            id: scoreWidthRow

                            listed: false
                            objectName: "lowerPanelScoreWidthMenuItem"
                            command: "view.lowerPanelScoreWidth"
                            text: qsTr("Score width")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            chosen: !lowerPanelState.fullWidth
                            onTurned: lowerPanelState.fullWidth = false
                        }
                        MenuAct {
                            id: fullWidthRow

                            listed: false
                            objectName: "lowerPanelFullWidthMenuItem"
                            command: "view.lowerPanelFullWidth"
                            text: qsTr("Full window width")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            chosen: lowerPanelState.fullWidth
                            onTurned: lowerPanelState.fullWidth = true
                        }
                        MenuTiles {
                            title: qsTr("Lower panel width")
                            rows: [scoreWidthRow, fullWidthRow]
                            tiles: [{ name: qsTr("Score"), part: "M8 14H16V19H8Z" }, { name: qsTr("Window"), part: "M5 14H19V19H5Z" }]
                        }
                        AppMenuHeading { title: PanelNames.title("piano-roll") }
                        MenuAct {
                            id: rollZoomInRow

                            listed: false
                            command: "panel.zoomIn"
                            text: qsTr("Zoom in")
                            disabledReason: panelHosts.rollShown ? qsTr("The zoom limit has been reached.") : qsTr("Open the piano roll first.")
                            enabled: panelHosts.rollShown && panelHosts.roll.axis.canZoomIn
                            onTurned: panelHosts.roll.axis.zoomIn()
                        }
                        MenuAct {
                            id: rollZoomOutRow

                            listed: false
                            command: "panel.zoomOut"
                            text: qsTr("Zoom out")
                            disabledReason: panelHosts.rollShown ? qsTr("The zoom limit has been reached.") : qsTr("Open the piano roll first.")
                            enabled: panelHosts.rollShown && panelHosts.roll.axis.canZoomOut
                            onTurned: panelHosts.roll.axis.zoomOut()
                        }
                        MenuStepper {
                            scene: "roll.zoom"
                            text: qsTr("Zoom")
                            enabled: panelHosts.rollShown
                            disabledReason: qsTr("Open the piano roll first.")
                            less: rollZoomOutRow
                            more: rollZoomInRow
                        }
                        MenuAct {
                            command: "panel.wholeSong"
                            text: qsTr("The whole song")
                            disabledReason: qsTr("Open the piano roll first.")
                            enabled: panelHosts.rollShown
                            onTurned: panelHosts.roll.axis.showWholeSong()
                        }
                        AppMenuHeading { title: qsTr("Piano roll lanes") }
                        MenuRows {
                            menu: lowerPanelMenu
                            first: 11
                            model: lowerLanes

                            delegate: MenuAct {
                                required property var model
                                readonly property string lane: model.lane

                                scene: "lane"
                                command: model.commandSuffix.length > 0 ? ("panel.lane" + model.commandSuffix) : ""
                                text: model.name
                                disabledReason: menuBar.songHint
                                enabled: window.hasScore
                                turns: true
                                chosen: model.shown
                                marked: !model.shown && model.hasPoints
                                onTurned: window.toggleLane(lane)
                            }
                        }
                    }
                    // How the window looks: the themes (ADR-0288), the page of
                    // the score in them (ADR-0289) and the size of it all.
                    AppMenu {
                        id: appearanceMenu

                        objectName: "appearanceMenu"
                        title: qsTr("Appearance")

                        MenuAct {
                            id: themeSystemRow

                            listed: false
                            command: "view.themeSystem"
                            text: qsTr("Like the system")
                            chosen: Themes.appearance === "system"
                            onTurned: Themes.appearance = "system"
                        }
                        MenuAct {
                            id: themeLightRow

                            listed: false
                            command: "view.themeLight"
                            text: qsTr("Light")
                            chosen: Themes.appearance === "light"
                            onTurned: Themes.appearance = "light"
                        }
                        MenuAct {
                            id: themeDarkRow

                            listed: false
                            command: "view.themeDark"
                            text: qsTr("Dark")
                            chosen: Themes.appearance === "dark"
                            onTurned: Themes.appearance = "dark"
                        }
                        MenuTiles {
                            title: qsTr("Light or dark")
                            rows: [themeSystemRow, themeLightRow, themeDarkRow]
                            tiles: [{ name: qsTr("System"), icon: Icons.window }, { name: qsTr("Light"), icon: Icons.sun },
                                    { name: qsTr("Dark"), icon: Icons.moon }]
                        }
                        // The rest in two columns by what they choose. Choosing a
                        // theme of the other kind than the window shows makes
                        // the window that kind.
                        MenuRows {
                            menu: appearanceMenu
                            first: 4
                            model: [...Themes.lightThemes.map(theme => ({ kind: "light", row: theme })),
                                    ...Themes.darkThemes.map(theme => ({ kind: "dark", row: theme })),
                                    ...[{ id: "", name: qsTr("As the theme") }, ...Themes.pages].map(page => ({ kind: "page", row: page })),
                                    ...[90, 100, 110, 120].map(size => ({ kind: "size", row: { id: size, name: size + " %" } }))]

                            delegate: MenuAct {
                                required property var modelData
                                readonly property string kind: modelData.kind
                                readonly property var row: modelData.row
                                readonly property var swatches: {
                                    const palette = kind === "light" || kind === "dark" ? Themes.paletteChoices[row.id] : "";
                                    return palette ? Themes.palettesFor(row.id).find(each => each.id === palette)?.samples ?? row.samples
                                                   : row.samples ?? null;
                                }
                                readonly property bool paletteChosen: kind === "light" || kind === "dark" ? Themes.current === row.id : chosen
                                readonly property string paletteNote: kind === "page" || kind === "size" ? group
                                    : !chosen || paletteChosen ? "" : kind === "light" ? qsTr("Preferred light theme") : qsTr("Preferred dark theme")

                                listed: false
                                scene: "look." + kind
                                group: kind === "light" ? qsTr("Light theme") : kind === "dark" ? qsTr("Dark theme")
                                     : kind === "size" ? qsTr("Interface size")
                                     : Themes.dark ? qsTr("Page in dark themes") : qsTr("Page in light themes")
                                text: row.name
                                chosen: row.id === (kind === "light" ? Themes.lightTheme : kind === "dark" ? Themes.darkTheme
                                                    : kind === "size" ? windowState.interfaceScale
                                                    : Themes.dark ? Themes.darkThemePage : Themes.lightThemePage)
                                onTurned: {
                                    if (kind === "size")
                                        windowState.interfaceScale = row.id;
                                    else if (kind !== "page")
                                        Themes.choose(row.id);
                                    else if (Themes.dark)
                                        Themes.darkThemePage = row.id;
                                    else
                                        Themes.lightThemePage = row.id;
                                }
                            }
                        }
                        MenuGroups {
                            menu: appearanceMenu
                            before: appearanceEnd
                        }
                        AppMenuSeparator { id: appearanceEnd }
                        AppMenuItem {
                            command: "view.mixerAppearance"
                            text: qsTr("Mixer appearance…")
                            onTriggered: mixerDialog.open()
                        }
                    }
                }

                AppMenu {
                    objectName: "noteMenu"
                    startsGroup: true
                    title: qsTr("&Note")
                    bar: menuBar

                    AppMenuHeading { title: qsTr("On the note") }
                    AppMenuItem {
                        command: "view.findSymbol"
                        text: qsTr("Find a symbol")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: window.findSymbol()
                    }
                    AppMenuItem {
                        command: "edit.symbol"
                        text: qsTr("Symbol of the note…")
                        readonly property string paletteWords: qsTr("vibrato bend slide palm mute colour drawing")
                        disabledReason: score.caretPage < 0 ? menuBar.caretHint
                                                            : qsTr("Put the caret on a note with a symbol")
                        enabled: score.caretPage >= 0 && noteSymbols.symbols.length > 0
                        onTriggered: scoreView.openSymbolMenuAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.chord"
                        text: qsTr("Chord symbol and explorer…")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openChordPopupAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.text"
                        text: qsTr("Text…")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openTextPopupAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.lyrics"
                        text: qsTr("Lyrics")
                        chosen: lyricSheetLoader.shown
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: window.toggleLyrics()
                    }
                    AppMenuItem {
                        command: "edit.mix"
                        text: qsTr("Volume and pan here…")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openMixPopupAtCaret()
                    }
                    AppMenuItem {
                        objectName: "chooseFretsItem"
                        command: "edit.chooseFrets"
                        text: qsTr("Choose strings and frets")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.chooseFrets())
                    }
                    AppMenuHeading { title: qsTr("Voices") }
                    AppMenuItem {
                        objectName: "swapVoices12Item"
                        command: "edit.swapVoices12"
                        text: qsTr("Swap voices 1 and 2")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Voice 1 or 2 must contain a beat.")
                        enabled: score.caretPage >= 0 && ((score.caretOccupiedVoices & 3) !== 0)
                        onTriggered: window.edit(() => score.swapVoices(1, 2))
                    }
                    AppMenuItem {
                        objectName: "clearVoiceItem"
                        command: "edit.clearVoice"
                        text: qsTr("Clear current voice")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                                 && ((score.caretOccupiedVoices & (1 << (score.caretVoice - 1))) !== 0)
                        onTriggered: window.edit(() => score.clearCaretVoice())
                    }
                    AppMenuHeading { title: qsTr("In the piano roll") }
                    AppMenu {
                        objectName: "rollSelectMenu"
                        title: qsTr("Select a note")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        MenuAct {
                            command: "roll.previousNote"
                            text: qsTr("Previous note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.navigateRollNote(ScoreDocument.RollDirection.Left,
                                                                false)
                        }
                        MenuAct {
                            command: "roll.nextNote"
                            text: qsTr("Next note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.navigateRollNote(ScoreDocument.RollDirection.Right,
                                                                false)
                        }
                        MenuAct {
                            command: "roll.higherNote"
                            text: qsTr("Higher note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.navigateRollNote(ScoreDocument.RollDirection.Up,
                                                                false)
                        }
                        MenuAct {
                            command: "roll.lowerNote"
                            text: qsTr("Lower note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.navigateRollNote(ScoreDocument.RollDirection.Down,
                                                                false)
                        }
                        AppMenuSeparator {}
                        MenuAct {
                            command: "roll.extendPrevious"
                            text: qsTr("Extend selection to previous note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.navigateRollNote(ScoreDocument.RollDirection.Left,
                                                                true)
                        }
                        MenuAct {
                            command: "roll.extendNext"
                            text: qsTr("Extend selection to next note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.navigateRollNote(ScoreDocument.RollDirection.Right,
                                                                true)
                        }
                    }
                    AppMenu {
                        objectName: "rollMoveMenu"
                        title: qsTr("Move and transpose")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        AppMenuHeading { title: qsTr("In time") }
                        MenuAct {
                            command: "roll.moveEarlier"
                            text: qsTr("Move earlier")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => {
                                const lane = window.notesLane();
                                if (lane)
                                    lane.moveSelectionByGrid(-1);
                                else
                                    score.moveRollSelectionTime(-1);
                            })
                        }
                        MenuAct {
                            command: "roll.moveLater"
                            text: qsTr("Move later")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => {
                                const lane = window.notesLane();
                                if (lane)
                                    lane.moveSelectionByGrid(1);
                                else
                                    score.moveRollSelectionTime(1);
                            })
                        }
                        MenuAct {
                            command: "roll.shorten"
                            text: qsTr("Shorten note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => {
                                const lane = window.notesLane();
                                if (lane)
                                    lane.resizeSelectionByGrid(-1);
                                else
                                    score.resizeRollSelectionBy(-1);
                            })
                        }
                        MenuAct {
                            command: "roll.lengthen"
                            text: qsTr("Lengthen note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => {
                                const lane = window.notesLane();
                                if (lane)
                                    lane.resizeSelectionByGrid(1);
                                else
                                    score.resizeRollSelectionBy(1);
                            })
                        }
                        AppMenuHeading { title: qsTr("In pitch") }
                        MenuAct {
                            command: "roll.transposeUp"
                            text: qsTr("Transpose up")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => score.transposeSelection(1))
                        }
                        MenuAct {
                            command: "roll.transposeDown"
                            text: qsTr("Transpose down")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => score.transposeSelection(-1))
                        }
                        MenuAct {
                            command: "roll.stringUp"
                            text: qsTr("Move to string above")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => score.shiftRollString(true))
                        }
                        MenuAct {
                            command: "roll.stringDown"
                            text: qsTr("Move to string below")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: window.edit(() => score.shiftRollString(false))
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.delete"
                            text: qsTr("Delete note")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: window.edit(() => score.removeRollSelection())
                        }
                    }
                    AppMenu {
                        objectName: "rollVelocityMenu"
                        title: qsTr("Velocity")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        MenuAct {
                            command: "roll.velocityUp"
                            text: qsTr("Raise velocities (+10)")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.offsetSelectedVelocities(10)
                        }
                        MenuAct {
                            command: "roll.velocityDown"
                            text: qsTr("Lower velocities (-10)")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.offsetSelectedVelocities(-10)
                        }
                        MenuAct {
                            command: "roll.scaleVelocitiesUp"
                            text: qsTr("Scale velocities up (110%)")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.scaleSelectedVelocities(110)
                        }
                        MenuAct {
                            command: "roll.scaleVelocitiesDown"
                            text: qsTr("Scale velocities down (90%)")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTurned: score.scaleSelectedVelocities(90)
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.resetVelocity"
                            text: qsTr("Reset velocities to dynamics")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select notes with edited velocities.")
                            enabled: window.hasScore && score.hasCustomSelectedVelocity
                            onTriggered: score.resetSelectedVelocities()
                        }
                    }
                    AppMenu {
                        objectName: "rollTimingMenu"
                        title: qsTr("Played timing")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        MenuAct {
                            turns: true
                            command: "roll.togglePlayedMode"
                            text: qsTr("Edit played timing")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            chosen: lowerLanes.playedMode
                            onTurned: lowerLanes.playedMode = !lowerLanes.playedMode
                        }
                        AppMenuItem {
                            command: "roll.quantize"
                            text: qsTr("Quantize played starts")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: score.quantizePlayedStarts(1, lowerLanes.quantizeGridDen,
                                                                    lowerLanes.quantizeStrength,
                                                                    lowerLanes.quantizeSwing)
                        }
                        AppMenuItem {
                            command: "roll.humanize"
                            text: qsTr("Humanize notes")
                            disabledReason: menuBar.songHint
                            enabled: window.hasScore
                            onTriggered: score.humanizeSelectedNotes(lowerLanes.humanizeAmount)
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.resetTiming"
                            text: qsTr("Reset played timing to notation")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select notes with edited timing.")
                            enabled: window.hasScore && score.hasCustomSelectedTiming
                            onTriggered: score.resetSelectedTiming()
                        }
                    }
                }

                AppMenu {
                    objectName: "measureMenu"
                    title: qsTr("&Measure")
                    bar: menuBar

                    AppMenuItem {
                        command: "edit.measure"
                        text: qsTr("Measure…")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openMeasurePopupAtCaret()
                    }
                    AppMenuItem {
                        objectName: "nameSectionItem"
                        disabledReason: menuBar.selectionHint
                        text: qsTr("Name section…")
                        enabled: score.hasSelection
                        onTriggered: scoreView.nameSection()
                    }
                    AppMenuItem {
                        command: "edit.tempoMap"
                        text: ActionLabels.tempoMap
                        enabled: window.hasScore
                        disabledReason: menuBar.songHint
                        readonly property string paletteWords: "bpm tempo map gradual accelerando ritardando mapa"
                        onTriggered: commandBar.toggleTempoMap()
                    }
                    AppMenuHeading { title: qsTr("Add and remove") }
                    AppMenuItem {
                        command: "edit.insertMeasure"
                        text: qsTr("Insert a measure")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openMeasureBatch(0)
                    }
                    AppMenuItem {
                        objectName: "duplicateLastItem"
                        disabledReason: menuBar.caretHint
                        text: qsTr("Duplicate last measure…")
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openMeasureBatch(2)
                    }
                    AppMenuItem {
                        objectName: "repeatSelectionItem"
                        disabledReason: menuBar.selectionHint
                        text: qsTr("Repeat selection…")
                        enabled: score.hasSelection
                        onTriggered: scoreView.openMeasureBatch(3)
                    }
                    AppMenuItem {
                        command: "edit.deleteMeasure"
                        text: qsTr("Delete the measure")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.removeMeasure())
                    }
                    AppMenuHeading { title: qsTr("Measures that add up") }
                    AppMenuItem {
                        objectName: "fillRestsItem"
                        command: "edit.fillWithRests"
                        text: qsTr("Fill with rests")
                        disabledReason: menuBar.caretHint
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.fillWithRests())
                    }
                    AppMenuItem {
                        command: "edit.measureIssues"
                        text: qsTr("Measures that do not add up…")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("All measures add up.")
                        enabled: window.hasScore && score.measureIssueCount > 0
                        onTriggered: window.showMeasureIssues()
                    }
                }

                AppMenu {
                    objectName: "trackMenu"
                    title: qsTr("Trac&k")
                    bar: menuBar

                    AppMenuItem {
                        objectName: "addTrackItem"
                        command: "edit.addTrack"
                        text: qsTr("Add track…")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        readonly property string paletteWords: qsTr("new track instrument")
                                                               + " add pista añadir instrumento"
                        onTriggered: window.openAddTrackDialog()
                    }
                    AppMenuItem {
                        objectName: "renameTrackItem"
                        text: qsTr("Rename the track…")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: window.renameTrack()
                    }
                    MenuAct {
                        objectName: "muteTrackItem"
                        turns: true
                        text: qsTr("Mute the track")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: menuBar.track.mute === true
                        onTurned: menuBar.hand.toggle("mute")
                    }
                    MenuAct {
                        objectName: "soloTrackItem"
                        turns: true
                        text: qsTr("Solo the track")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: menuBar.track.solo === true
                        onTurned: menuBar.hand.toggle("solo")
                    }
                    AppMenuItem {
                        objectName: "removeTrackItem"
                        text: qsTr("Remove the track")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("A song has one track at least.")
                        enabled: window.hasScore && score.trackNames.length > 1
                        onTriggered: score.removeTrack(menuBar.trackIndex)
                    }
                    AppMenuHeading { title: qsTr("Instrument") }
                    // The General MIDI program of the track shown (ADR-0206),
                    // and the one it plays from the caret on (ADR-0208).
                    ProgramMenu {
                        objectName: "trackSoundMenu"
                        document: score
                        track: menuBar.trackIndex
                    }
                    ProgramMenu {
                        objectName: "caretSoundMenu"
                        document: score
                        atCaret: true
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Choose a beat on a melodic track.")
                        enabled: score.caretPage >= 0 && program >= 0
                    }
                    AppMenuItem {
                        objectName: "removeSoundChangeItem"
                        command: "sound.removeChange"
                        text: qsTr("Remove the sound change here")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("There is no sound change at this beat.")
                        enabled: score.caretPage >= 0 && (score.caretMix.program?.here ?? false)
                        onTriggered: score.removeCaretSound()
                    }
                    AppMenuHeading { title: qsTr("Effects and amplifier") }
                    // The chain of effects the Effects tab shows (ADR-0413):
                    // its commands act on the card chosen last.
                    AppMenu {
                        id: effectsMenu

                        objectName: "effectsMenu"
                        title: qsTr("Effects")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        MenuAct {
                            id: trackChainRow

                            listed: false
                            command: "effects.trackChain"
                            text: qsTr("The track's effects")
                            chosen: effectChain.chain === "track"
                            onTurned: {
                                effectChain.pinnedTrack = -1;
                                effectChain.chain = "track";
                                effectChain.show();
                            }
                        }
                        MenuAct {
                            id: reverbChainRow

                            listed: false
                            command: "effects.reverbChain"
                            text: qsTr("The reverb bus's effects")
                            chosen: effectChain.chain === "reverb"
                            onTurned: {
                                effectChain.chain = "reverb";
                                effectChain.show();
                            }
                        }
                        MenuAct {
                            id: delayChainRow

                            listed: false
                            command: "effects.delayChain"
                            text: qsTr("The delay bus's effects")
                            chosen: effectChain.chain === "delay"
                            onTurned: {
                                effectChain.chain = "delay";
                                effectChain.show();
                            }
                        }
                        MenuAct {
                            id: masterChainRow

                            listed: false
                            command: "effects.masterChain"
                            text: qsTr("The master's effects")
                            chosen: effectChain.chain === "master"
                            onTurned: {
                                effectChain.chain = "master";
                                effectChain.show();
                            }
                        }
                        MenuTiles {
                            cells: true
                            title: qsTr("Chain")
                            rows: [trackChainRow, reverbChainRow, delayChainRow, masterChainRow]
                            tiles: [{ name: qsTr("Track") }, { name: qsTr("Reverb") }, { name: qsTr("Delay") }, { name: qsTr("Master") }]
                        }
                        AppMenuHeading {
                            title: effectChain.current >= 0 ? qsTr("The effect chosen: %1").arg(effectChain.currentName)
                                                            : qsTr("The effect chosen")
                        }
                        MenuAct {
                            objectName: "bypassEffectItem"
                            command: "effects.bypass"
                            text: effectChain.current < 0
                                  ? qsTr("Turn the effect off")
                                  : effectChain.currentBypassed
                                    ? qsTr("Turn %1 on").arg(effectChain.currentName)
                                    : qsTr("Turn %1 off").arg(effectChain.currentName)
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select an effect first.")
                            enabled: effectChain.current >= 0
                            onTurned: effectChain.setBypassed(effectChain.current,
                                                                 !effectChain.currentBypassed)
                        }
                        MenuAct {
                            command: "effects.moveEarlier"
                            text: qsTr("Move the effect earlier")
                            disabledReason: !window.hasScore ? menuBar.songHint : effectChain.current < 0 ? qsTr("Select an effect first.") : qsTr("This effect is already first.")
                            enabled: effectChain.current > 0
                            onTurned: effectChain.move(effectChain.current,
                                                          effectChain.current - 1)
                        }
                        MenuAct {
                            command: "effects.moveLater"
                            text: qsTr("Move the effect later")
                            disabledReason: !window.hasScore ? menuBar.songHint : effectChain.current < 0 ? qsTr("Select an effect first.") : qsTr("This effect is already last.")
                            enabled: effectChain.current >= 0
                                     && effectChain.current < effectChain.count - 1
                            onTurned: effectChain.move(effectChain.current,
                                                          effectChain.current + 1)
                        }
                        AppMenuItem {
                            command: "effects.remove"
                            text: effectChain.current < 0
                                  ? qsTr("Remove the effect")
                                  : qsTr("Remove %1").arg(effectChain.currentName)
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select an effect first.")
                            enabled: effectChain.current >= 0
                            onTriggered: effectChain.remove(effectChain.current)
                        }
                        AppMenuSeparator {}
                        AppMenu {
                            id: addEffectMenu

                            objectName: "addEffectMenu"
                            title: qsTr("Add effect")
                            disabledReason: !window.hasScore ? menuBar.songHint : effectChain.full ? qsTr("The effect chain is full.") : qsTr("Choose an effect chain.")
                            enabled: effectChain.ready && !effectChain.full

                            Instantiator {
                                model: effectChain.kinds

                                delegate: AppMenuItem {
                                    required property var modelData

                                    listed: false
                                    group: modelData.group
                                    scene: "effect"
                                    command: "effects.add." + modelData.kind
                                    text: modelData.name
                                    onTriggered: {
                                        if (effectChain.add(modelData.kind))
                                            effectChain.show();
                                    }
                                }
                                onObjectAdded: (index, object) => addEffectMenu.insertItem(index,
                                                                                           object)
                                onObjectRemoved: (index, object) => addEffectMenu.removeItem(object)
                            }
                            MenuGroups { menu: addEffectMenu }
                        }
                    }
                    // The guitar rig the Rig tab shows (ADR-0441): its commands
                    // act on the block chosen last.
                    AppMenu {
                        id: rigMenu

                        objectName: "rigMenu"
                        title: qsTr("Rig")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        AppMenuItem {
                            objectName: "chooseRigItem"
                            command: "rig.choose"
                            text: qsTr("Choose a rig…")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Choose a track.")
                            enabled: rigEditor.ready
                            onTriggered: {
                                rigEditor.show();
                                rigEditor.browse();
                            }
                        }
                        AppMenuItem {
                            objectName: "saveRigItem"
                            command: "rig.saveMine"
                            text: qsTr("Save the rig to my rigs…")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Choose a rig for the track first.")
                            enabled: rigEditor.hasRig
                            onTriggered: {
                                rigEditor.show();
                                rigEditor.browse(true);
                            }
                        }
                        AppMenu {
                            id: loadRigMenu

                            objectName: "loadRigMenu"
                            title: qsTr("Add a rig of Ghostnote")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Choose a track.")
                            enabled: rigEditor.ready

                            Instantiator {
                                model: rigEditor.builtins

                                delegate: AppMenuItem {
                                    required property var modelData

                                    scene: "rig.load"
                                    command: "rig.load." + modelData.name
                                    text: modelData.title
                                    onTriggered: {
                                        if (rigEditor.loadBuiltin(modelData.name))
                                            rigEditor.show();
                                    }
                                }
                                onObjectAdded: (index, object) => loadRigMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => loadRigMenu.removeItem(object)
                            }
                        }
                        AppMenuItem {
                            objectName: "editRigItem"
                            command: "rig.board"
                            text: rigEditor.board ? qsTr("Quick view of the rig") : qsTr("Edit rig")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Choose a rig for the track first.")
                            enabled: rigEditor.hasRig
                            onTriggered: {
                                rigEditor.show();
                                rigEditor.board = !rigEditor.board;
                            }
                        }
                        AppMenuHeading {
                            title: rigEditor.current >= 0 ? qsTr("The block chosen: %1").arg(rigEditor.currentName)
                                                          : qsTr("The block chosen")
                        }
                        MenuAct {
                            objectName: "bypassRigBlockItem"
                            command: "rig.bypass"
                            text: rigEditor.current < 0
                                  ? qsTr("Turn the block on or off")
                                  : rigEditor.currentBypassed
                                    ? qsTr("Turn %1 on").arg(rigEditor.currentName)
                                    : qsTr("Turn %1 off").arg(rigEditor.currentName)
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select a block of the rig first.")
                            enabled: rigEditor.current >= 0
                            onTurned: rigEditor.setBypassed(rigEditor.current,
                                                               !rigEditor.currentBypassed)
                        }
                        AppMenu {
                            id: addBlockMenu

                            objectName: "addBlockMenu"
                            title: qsTr("Add a block after the selected one")
                            disabledReason: !window.hasScore ? menuBar.songHint : !rigEditor.hasRig ? qsTr("Choose a rig for the track first.") : qsTr("The rig holds as many blocks as it may.")
                            enabled: rigEditor.hasRig && !rigEditor.full

                            Instantiator {
                                model: rigEditor.blockCategories.reduce((all, each) => [...all, ...each.kinds.map(
                                           kind => ({ kind: kind.kind, name: kind.name, group: each.title }))], [])

                                delegate: AppMenuItem {
                                    required property var modelData

                                    listed: false
                                    group: modelData.group
                                    scene: "rig.add"
                                    command: "rig.add." + modelData.kind
                                    text: modelData.name
                                    onTriggered: rigEditor.addAfterCurrent(modelData.kind)
                                }
                                onObjectAdded: (index, object) => addBlockMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => addBlockMenu.removeItem(object)
                            }
                            MenuGroups { menu: addBlockMenu }
                        }
                        MenuAct {
                            command: "rig.moveEarlier"
                            text: qsTr("Move the block earlier")
                            disabledReason: !window.hasScore ? menuBar.songHint : rigEditor.current < 0 ? qsTr("Select a block of the rig first.") : qsTr("This block is already first.")
                            enabled: rigEditor.current > 0
                            onTurned: rigEditor.move(rigEditor.current, rigEditor.current - 1)
                        }
                        MenuAct {
                            command: "rig.moveLater"
                            text: qsTr("Move the block later")
                            disabledReason: !window.hasScore ? menuBar.songHint : rigEditor.current < 0 ? qsTr("Select a block of the rig first.") : qsTr("This block is already last.")
                            enabled: rigEditor.current >= 0
                                     && rigEditor.current < rigEditor.count - 1
                            onTurned: rigEditor.move(rigEditor.current, rigEditor.current + 1)
                        }
                        AppMenu {
                            id: connectMenu

                            objectName: "connectMenu"
                            /// The blocks the selected one may feed, read as the menu opens.
                            property var targets: []

                            title: qsTr("Connect the block to…")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select a block of the rig first.")
                            enabled: rigEditor.current >= 0
                            onAboutToShow: targets = rigEditor.connectTargets()

                            Instantiator {
                                model: connectMenu.targets.length > 0 ? connectMenu.targets
                                       : [{ row: -1, name: qsTr("No block it may feed") }]

                                delegate: AppMenuItem {
                                    required property var modelData

                                    scene: "rig.connect"
                                    command: "rig.connect." + modelData.row
                                    text: modelData.name
                                    enabled: modelData.row >= 0
                                    onTriggered: rigEditor.connectCurrentTo(modelData.row)
                                }
                                onObjectAdded: (index, object) => connectMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => connectMenu.removeItem(object)
                            }
                        }
                        AppMenuItem {
                            objectName: "addPathItem"
                            command: "rig.addPath"
                            text: rigEditor.rangeFrom >= 0 ? qsTr("Add a path beside the blocks chosen")
                                                          : qsTr("Add a path beside the block")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select a block of the rig first.")
                            enabled: rigEditor.current >= 0
                            onTriggered: rigEditor.addPathAroundCurrent()
                        }
                        AppMenuItem {
                            command: "rig.remove"
                            text: rigEditor.current < 0 ? qsTr("Remove the block")
                                                        : qsTr("Remove %1").arg(rigEditor.currentName)
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select a block of the rig first.")
                            enabled: rigEditor.current >= 0
                            onTriggered: rigEditor.remove(rigEditor.current)
                        }
                        AppMenuHeading { title: qsTr("Board and snapshots") }
                        AppMenuItem {
                            objectName: "layOutRigItem"
                            command: "rig.layOut"
                            text: qsTr("Lay out the board again")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("No block stands where it was put.")
                            enabled: rigEditor.canLayOut
                            onTriggered: rigEditor.layOut()
                        }
                        AppMenuItem {
                            objectName: "clearClipsItem"
                            command: "rig.clearClips"
                            text: qsTr("Clear the clip lights")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("No block has clipped, or the Rig tab is not showing.")
                            enabled: rigEditor.costs.anyClipped
                            onTriggered: rigEditor.costs.clearClips()
                        }
                        AppMenuItem {
                            objectName: "storeSnapshotItem"
                            command: "rig.snapshotStore"
                            text: qsTr("Store a snapshot")
                            disabledReason: !window.hasScore ? menuBar.songHint : !rigEditor.hasRig ? qsTr("Choose a rig for the track first.") : rigEditor.storeReason
                            enabled: rigEditor.canStore
                            onTriggered: rigEditor.storeSnapshot()
                        }
                        AppMenuItem {
                            objectName: "snapshotBackItem"
                            command: "rig.snapshotBack"
                            text: qsTr("Back to the rig's value")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Turn a knob with a snapshot shown first.")
                            enabled: rigEditor.touchedHeld
                            onTriggered: rigEditor.takeBackTouched()
                        }
                        AppMenuItem {
                            objectName: "snapshotGiveItem"
                            command: "rig.snapshotGive"
                            text: qsTr("Give it to the whole rig")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Turn a knob with a snapshot shown first.")
                            enabled: rigEditor.touchedGives
                            onTriggered: rigEditor.giveTouchedToRig()
                        }
                    }
                }

                // The layout adjustments at the caret (ADR-0152), each one undo
                // step.
                AppMenu {
                    objectName: "layoutMenu"
                    startsGroup: true
                    title: qsTr("&Layout")
                    bar: menuBar

                    AppMenuHeading { title: qsTr("Room") }
                    MenuAct {
                        id: moreRoomRow

                        listed: false
                        objectName: "moreRoomItem"
                        command: "layout.moreRoom"
                        text: qsTr("More room before the beat")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTurned: score.changeRoom(1)
                    }
                    MenuAct {
                        id: lessRoomRow

                        listed: false
                        objectName: "lessRoomItem"
                        command: "layout.lessRoom"
                        text: qsTr("Less room before the beat")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTurned: score.changeRoom(-1)
                    }
                    MenuAct {
                        id: noRoomRow

                        listed: false
                        objectName: "noRoomItem"
                        command: "layout.noRoom"
                        text: qsTr("Reset room before the beat")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("This beat already has its default spacing.")
                        enabled: window.atCaret && score.caretRoom !== 0
                        onTurned: score.removeRoom()
                    }
                    MenuStepper {
                        objectName: "roomStepper"
                        scene: "layout.room"
                        text: qsTr("Before the beat")
                        enabled: window.atCaret
                        disabledReason: menuBar.caretHint
                        less: lessRoomRow
                        more: moreRoomRow
                        back: noRoomRow
                        value: (score.caretRoom > 0 ? "+" : "") + (score.caretRoom / 4).toLocaleString(Qt.locale(), "f", score.caretRoom % 4 === 0 ? 0 : score.caretRoom % 2 === 0 ? 1 : 2)
                    }
                    MenuAct {
                        id: looserRow

                        listed: false
                        objectName: "looserItem"
                        command: "layout.looser"
                        text: qsTr("Looser measure")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTurned: score.changeMeasureSpacing(10)
                    }
                    MenuAct {
                        id: tighterRow

                        listed: false
                        objectName: "tighterItem"
                        command: "layout.tighter"
                        text: qsTr("Tighter measure")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTurned: score.changeMeasureSpacing(-10)
                    }
                    MenuAct {
                        id: spacedRow

                        listed: false
                        objectName: "spacedAsOthersItem"
                        command: "layout.spacedAsOthers"
                        text: qsTr("Reset measure spacing")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTurned: score.resetMeasureSpacing()
                    }
                    MenuStepper {
                        objectName: "widthStepper"
                        scene: "layout.width"
                        text: qsTr("Measure width")
                        enabled: window.atCaret
                        disabledReason: menuBar.caretHint
                        less: tighterRow
                        more: looserRow
                        back: spacedRow
                        value: score.caretSpacing + " %"
                    }
                    MenuAct {
                        id: autoBreakRow

                        listed: false
                        objectName: "autoBreakItem"
                        command: "layout.breakAsItFalls"
                        text: qsTr("Break as it falls")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Choose a measure after the first one.")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.Auto
                        onTurned: score.setCaretBreak(ScoreDocument.Auto)
                    }
                    MenuAct {
                        id: systemBreakRow

                        listed: false
                        objectName: "systemBreakItem"
                        command: "layout.systemBreak"
                        text: qsTr("Start a system here")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Choose a measure after the first one.")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.System
                        onTurned: window.toggleBreak(ScoreDocument.System)
                    }
                    MenuAct {
                        id: pageBreakRow

                        listed: false
                        objectName: "pageBreakItem"
                        command: "layout.pageBreak"
                        text: qsTr("Start a page here")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Choose a measure after the first one.")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.Page
                        onTurned: window.toggleBreak(ScoreDocument.Page)
                    }
                    MenuAct {
                        id: keepRow

                        listed: false
                        objectName: "keepItem"
                        command: "layout.keepWithBefore"
                        text: qsTr("Keep with the measure before")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Choose a measure after the first one.")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.Keep
                        onTurned: window.toggleBreak(ScoreDocument.Keep)
                    }
                    MenuTiles {
                        objectName: "breakTiles"
                        title: window.atCaret ? qsTr("Measure %1 starts").arg(score.caretMeasure + 1) : qsTr("The measure starts")
                        rows: [autoBreakRow, systemBreakRow, pageBreakRow, keepRow]
                        tiles: [{ name: qsTr("As it falls"), icon: Icons.breakAuto }, { name: qsTr("A system"), icon: Icons.systemBreak },
                                { name: qsTr("A page"), icon: Icons.pageBreak },
                                { name: score.caretMeasure > 0 ? qsTr("With %1").arg(score.caretMeasure) : qsTr("Kept"), icon: Icons.keepWith }]
                    }
                    AppMenuHeading { title: qsTr("Breaks and adjustments") }
                    AppMenuItem {
                        objectName: "lockBreaksItem"
                        command: "layout.lockBreaks"
                        text: score.hasSelection ? qsTr("Lock the system breaks of the selection")
                                                 : qsTr("Lock the system breaks")
                        disabledReason: !window.atCaret ? menuBar.caretHint : qsTr("Wait for the layout to finish.")
                        enabled: window.atCaret && !score.busy
                        onTriggered: score.lockBreaks()
                    }
                    AppMenuItem {
                        objectName: "unlockBreaksItem"
                        command: "layout.unlockBreaks"
                        text: score.hasSelection ? qsTr("Unlock the system breaks of the selection")
                                                 : qsTr("Unlock the system breaks")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTriggered: score.unlockBreaks()
                    }
                    MenuAct {
                        turns: true
                        objectName: "layoutMarksItem"
                        command: "layout.showAdjustments"
                        text: qsTr("Show layout adjustments")
                        chosen: window.layoutMarks
                        onTurned: window.layoutMarks = !window.layoutMarks
                    }
                    AppMenuItem {
                        objectName: "clearLayoutItem"
                        command: "layout.clearAdjustments"
                        text: qsTr("Clear layout adjustments…")
                        disabledReason: menuBar.caretHint
                        enabled: window.atCaret
                        onTriggered: window.made(clearLayoutDialogLoader).open()
                    }
                    AppMenuHeading { title: qsTr("Page") }
                    AppMenu {
                        id: headingMenu

                        objectName: "headingMenu"
                        title: qsTr("Page heading")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        Instantiator {
                            model: [[0, qsTr("Title")], [1, qsTr("Subtitle")], [2, qsTr("Artist")], [4, qsTr("Words by")], [5, qsTr("Music by")]]

                            delegate: AppMenuItem {
                                required property var modelData
                                readonly property int line: modelData[0]

                                scene: "heading"
                                text: modelData[1]
                                value: score.credits[line] || qsTr("Empty")
                                onTriggered: scoreView.editHeading(line)
                            }
                            onObjectAdded: (index, object) => headingMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => headingMenu.removeItem(object)
                        }
                    }
                    AppMenuItem {
                        command: "layout.settings"
                        text: qsTr("Layout settings…")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: window.made(layoutSettingsDialogLoader).open()
                    }
                }

                AppMenu {
                    objectName: "soundMenu"
                    title: qsTr("&Sound")
                    bar: menuBar

                    AppMenuHeading { title: qsTr("Playback") }
                    AppMenuItem {
                        command: "sound.play"
                        text: audio.playingSong ? qsTr("Pause") : qsTr("Play")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTriggered: audio.togglePlayback()
                    }
                    AppMenuItem {
                        command: "sound.stop"
                        text: qsTr("Back to the start")
                        disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Playback is already at the start.")
                        enabled: window.hasScore && (audio.playingSong || audio.position > 0)
                        onTriggered: audio.stopPlayback()
                    }
                    MenuAct {
                        id: slowerRow

                        listed: false
                        objectName: "slowerItem"
                        command: "sound.slower"
                        text: ActionLabels.slower
                        readonly property string paletteWords: "slower practice tempo lento práctica"
                        disabledReason: qsTr("Speed is at its minimum of 25%.")
                        enabled: score.speed > 25
                        onTurned: score.speed = score.speed - 1
                    }
                    MenuAct {
                        id: fasterRow

                        listed: false
                        objectName: "fasterItem"
                        command: "sound.faster"
                        text: ActionLabels.faster
                        readonly property string paletteWords: "faster practice tempo rápido práctica"
                        disabledReason: qsTr("Speed is at its maximum of 200%.")
                        enabled: score.speed < 200
                        onTurned: score.speed = score.speed + 1
                    }
                    MenuAct {
                        id: normalSpeedRow

                        listed: false
                        text: qsTr("Normal speed")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTurned: score.speed = 100
                    }
                    MenuStepper {
                        objectName: "speedStepper"
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        scene: "sound.speed"
                        text: qsTr("Speed")
                        less: slowerRow
                        more: fasterRow
                        value: score.speed + " %"
                        back: normalSpeedRow
                    }
                    MenuAct {
                        turns: true
                        command: "sound.follow"
                        text: qsTr("Follow playback")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: scoreView.followCursor
                        onTurned: scoreView.followCursor = !scoreView.followCursor
                    }
                    AppMenuHeading { title: qsTr("Practise") }
                    MenuAct {
                        turns: true
                        command: "sound.metronome"
                        text: qsTr("Metronome")
                        chosen: score.metronome
                        onTurned: score.metronome = !score.metronome
                    }
                    MenuAct {
                        turns: true
                        command: "sound.countIn"
                        text: qsTr("Count-in")
                        chosen: audio.countIn
                        onTurned: audio.countIn = !audio.countIn
                    }
                    MenuAct {
                        turns: true
                        objectName: "trainerItem"
                        command: "sound.trainer"
                        text: qsTr("Speed trainer")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        chosen: audio.trainer
                        onTurned: audio.trainer = !audio.trainer
                    }
                    AppMenuItem {
                        objectName: "pedalItem"
                        command: "sound.pedal"
                        text: footPedal.listening ? qsTr("MIDI pedal: %1").arg(footPedal.inputName)
                                              : qsTr("MIDI pedal…")
                        onTriggered: window.made(pedalDialogLoader).open()
                    }
                    AppMenuHeading { title: qsTr("Loop") }
                    MenuAct {
                        command: "sound.loop"
                        text: ActionLabels.loop(audio.loopMarked, audio.looping)
                        readonly property string paletteWords: "A-B loop repeat start end bucle repetir inicio fin"
                        readonly property string paletteNote: ActionLabels.loopHelp(audio.loopMarked, audio.looping)
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore
                        onTurned: audio.markLoop()
                    }
                    AppMenuItem {
                        objectName: "loopSelectionItem"
                        disabledReason: menuBar.selectionHint
                        text: qsTr("Loop selection")
                        enabled: score.hasSelection
                        onTriggered: scoreView.loopMeasures(score.selectionFirst, score.selectionLast)
                    }
                    // The song's named loops (ADR-0197): choosing one loops
                    // its measures at once.
                    AppMenu {
                        id: loopsMenu

                        objectName: "loopsMenu"
                        title: qsTr("Saved loops")
                        disabledReason: menuBar.songHint
                        enabled: window.hasScore

                        /// After its row has answered: the row goes with the loop.
                        function remove(name: string) {
                            Qt.callLater(() => score.removeLoop(name));
                        }

                        Instantiator {
                            model: score.loops

                            delegate: AppMenuItem {
                                required property var modelData

                                scene: "loop"
                                text: qsTr("%1 (measures %2 to %3)").arg(modelData.name)
                                      .arg(modelData.first + 1).arg(modelData.last + 1)
                                rightPadding: Theme.scaled(34)
                                Keys.onDeletePressed: loopsMenu.remove(modelData.name)
                                onTriggered: window.playLoop(modelData.name, modelData.first,
                                                             modelData.last)

                                IconButton {
                                    anchors.right: parent.right
                                    anchors.rightMargin: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    implicitWidth: Theme.scaled(24)
                                    implicitHeight: implicitWidth
                                    padding: Theme.scaled(5)
                                    iconPath: Icons.close
                                    tip: qsTr("Remove the loop “%1”").arg(modelData.name)
                                    focusPolicy: Qt.NoFocus
                                    onClicked: loopsMenu.remove(modelData.name)
                                }
                            }
                            onObjectAdded: (index, object) => loopsMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => loopsMenu.removeItem(object)
                        }
                        // The cross of each has no name of its own for the palette.
                        MenuRows {
                            menu: loopsMenu
                            first: score.loops.length
                            model: score.loops

                            delegate: AppMenuItem {
                                required property var modelData

                                listed: false
                                text: qsTr("Remove the loop “%1”").arg(modelData.name)
                                onTriggered: loopsMenu.remove(modelData.name)
                            }
                        }
                        AppMenuSeparator {
                            visible: score.loops.length > 0
                            height: visible ? implicitHeight : 0
                        }
                        AppMenuItem {
                            objectName: "saveLoopItem"
                            text: audio.looping ? qsTr("Save the A–B loop…")
                                                : qsTr("Save the selected measures as a loop…")
                            disabledReason: !window.hasScore ? menuBar.songHint : qsTr("Select measures or mark an A–B loop.")
                            enabled: audio.looping || score.hasSelection
                            onTriggered: window.askLoopName()
                        }
                    }
                    AppMenuHeading { title: qsTr("Audio") }
                    AppMenu {
                        objectName: "soundbankMenu"
                        title: qsTr("Soundbank")

                        AppMenuHeading { title: qsTr("Every instrument") }
                        AppMenuItem {
                            command: "sound.soundFont"
                            text: audio.loadingSoundFont ? qsTr("Opening the SoundFont…")
                                                         : audio.soundFontName.length > 0
                                                           ? qsTr("SoundFont: %1").arg(audio.soundFontName)
                                                           : qsTr("Choose a SoundFont…")
                            disabledReason: qsTr("Wait for the instrument to finish loading.")
                            enabled: !audio.loadingSoundFont
                            onTriggered: soundFontDialog.open()
                        }
                        AppMenuItem {
                            command: "sound.includedSoundFont"
                            // The SoundFont that comes with Ghostnote (ADR-0069), back
                            // after another sound was chosen.
                            shown: audio.includedSoundFont.length > 0
                            text: qsTr("Use the included SoundFont")
                            disabledReason: audio.loadingSoundFont ? qsTr("Wait for the instrument to finish loading.") : qsTr("This sound is already in use.")
                            enabled: audio.soundFont !== audio.includedSoundFont
                                     && !audio.loadingSoundFont
                            onTriggered: audio.setSoundFont(audio.includedSoundFont)
                        }
                        AppMenuItem {
                            command: "sound.builtinSynth"
                            text: qsTr("Use the built-in synthesizer")
                            disabledReason: audio.loadingSoundFont ? qsTr("Wait for the instrument to finish loading.") : qsTr("This sound is already in use.")
                            enabled: (audio.soundFont.length > 0 || audio.guitarSfz.length > 0
                                      || audio.bassSfz.length > 0 || audio.drumSfz.length > 0)
                                     && !audio.loadingSoundFont
                            onTriggered: audio.useBuiltinSound()
                        }
                        AppMenuHeading { title: qsTr("Guitars, basses and drums") }
                        AppMenuItem {
                            command: "sound.guitarSfz"
                            text: audio.guitarSfzName.length > 0
                                  ? qsTr("Guitars: %1").arg(audio.guitarSfzName)
                                  : qsTr("Choose an SFZ instrument for the guitars…")
                            disabledReason: qsTr("Wait for the instrument to finish loading.")
                            enabled: !audio.loadingSoundFont
                            onTriggered: {
                                sfzDialog.tracks = "guitars";
                                sfzDialog.open();
                            }
                        }
                        AppMenuItem {
                            command: "sound.includedGuitar"
                            // The guitar SFZ instrument that comes with Ghostnote
                            // (ADR-0072).
                            shown: audio.includedGuitarSfz.length > 0
                            text: qsTr("Use the included guitar")
                            disabledReason: audio.loadingSoundFont ? qsTr("Wait for the instrument to finish loading.") : qsTr("This sound is already in use.")
                            enabled: audio.guitarSfz !== audio.includedGuitarSfz
                                     && !audio.loadingSoundFont
                            onTriggered: audio.setSfz("guitars", audio.includedGuitarSfz)
                        }
                        AppMenuItem {
                            command: "sound.bassSfz"
                            text: audio.bassSfzName.length > 0
                                  ? qsTr("Basses: %1").arg(audio.bassSfzName)
                                  : qsTr("Choose an SFZ instrument for the basses…")
                            disabledReason: qsTr("Wait for the instrument to finish loading.")
                            enabled: !audio.loadingSoundFont
                            onTriggered: {
                                sfzDialog.tracks = "basses";
                                sfzDialog.open();
                            }
                        }
                        AppMenuItem {
                            command: "sound.drumSfz"
                            text: audio.drumSfzName.length > 0
                                  ? qsTr("Drums: %1").arg(audio.drumSfzName)
                                  : qsTr("Choose an SFZ instrument for the drums…")
                            disabledReason: qsTr("Wait for the instrument to finish loading.")
                            enabled: !audio.loadingSoundFont
                            onTriggered: {
                                sfzDialog.tracks = "percussion";
                                sfzDialog.open();
                            }
                        }
                    }
                    AppMenu {
                        // The output device (ADR-0122), looked for each time
                        // the menu opens: one may have been plugged in.
                        id: outputMenu

                        objectName: "outputMenu"
                        title: audio.outputDeviceName.length > 0
                               ? qsTr("Output: %1").arg(audio.outputDeviceName)
                               : qsTr("Output: system default")

                        Connections {
                            target: outputMenu

                            function onAboutToShow() {
                                audio.listOutputDevices();
                            }
                        }
                        AppMenuItem {
                            scene: "output"
                            text: qsTr("System default")
                            chosen: audio.outputDeviceName.length === 0
                            onTriggered: audio.setOutputDevice("", "")
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            scene: "output"
                            shown: audio.outputDevices.length === 0
                            enabled: false
                            text: audio.listingOutputDevices ? qsTr("Looking for devices…")
                                                             : qsTr("No output device found")
                        }
                        Instantiator {
                            model: audio.outputDevices

                            delegate: AppMenuItem {
                                required property var modelData

                                scene: "output"
                                text: modelData.type + " / " + modelData.name
                                chosen: audio.outputDeviceType === modelData.type
                                        && audio.outputDeviceName === modelData.name
                                onTriggered: audio.setOutputDevice(modelData.type, modelData.name)
                            }
                            // After the default, the separator and the note.
                            onObjectAdded: (index, object) => {
                                outputMenu.insertItem(index + 3, object);
                                outputMenu.fitWidth();
                            }
                            onObjectRemoved: (index, object) => outputMenu.removeItem(object)
                        }
                    }
                    AppMenuItem {
                        command: "sound.testTone"
                        text: audio.playing ? qsTr("Playing…") : qsTr("Play a test tone")
                        disabledReason: qsTr("Stop playback first.")
                        enabled: !audio.playing
                        onTriggered: audio.playTestTone(440, 1.5)
                    }
                }

                AppMenu {
                    objectName: "helpMenu"
                    startsGroup: true
                    title: qsTr("&Help")
                    bar: menuBar

                    AppMenuItem {
                        command: "help.findCommand"
                        // Every command by name, with its keys (ADR-0135).
                        objectName: "findCommand"
                        text: qsTr("Find a command…")
                        onTriggered: commandPalette.show("")
                    }
                    AppMenuItem {
                        command: "help.keyboardGuide"
                        // The score's keys and the commands' (ADR-0205).
                        objectName: "keyboardGuideItem"
                        text: qsTr("Keyboard guide…")
                        onTriggered: window.made(keyboardGuideLoader).open()
                    }
                    AppMenuHeading { title: qsTr("Chat") }
                    AppMenu {
                        objectName: "chatMenu"
                        title: qsTr("Chat actions")
                        enabled: window.hasScore
                        disabledReason: menuBar.songHint

                        AppMenuItem {
                            command: "chat.new"
                            text: qsTr("New chat")
                            enabled: window.hasScore && chatPaneLoader.item?.canStop !== true
                            disabledReason: window.hasScore ? qsTr("Stop the current reply first.")
                                                            : menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                        AppMenuItem {
                            command: "chat.history"
                            text: qsTr("Chat history")
                            enabled: window.hasScore && chatPaneLoader.item?.canStop !== true
                            disabledReason: window.hasScore ? qsTr("Stop the current reply first.")
                                                            : menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                        AppMenuItem {
                            command: "chat.context"
                            text: qsTr("Change chat context")
                            enabled: window.hasScore
                            disabledReason: menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                        AppMenuItem {
                            command: "chat.send"
                            text: qsTr("Send message")
                            enabled: window.hasScore && chatPaneLoader.item?.canSend === true
                            disabledReason: window.hasScore ? qsTr("Write a message and choose a destination first.")
                                                            : menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                        AppMenuItem {
                            command: "chat.stop"
                            text: qsTr("Stop reply")
                            enabled: window.hasScore && chatPaneLoader.item?.canStop === true
                            disabledReason: window.hasScore ? qsTr("No reply is in progress.")
                                                            : menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                        AppMenuItem {
                            command: "chat.undo"
                            text: qsTr("Undo chat changes")
                            enabled: window.hasScore && chatPaneLoader.item?.canUndo === true
                            disabledReason: window.hasScore ? qsTr("There are no chat changes to undo.")
                                                            : menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                        AppMenuItem {
                            command: "chat.settings"
                            text: qsTr("Chat settings")
                            enabled: window.hasScore
                            disabledReason: menuBar.songHint
                            onTriggered: window.runChat(command)
                        }
                    }
                    AppMenuHeading { title: "Ghostnote" }
                    AppMenuItem {
                        objectName: "checkForUpdates"
                        command: "help.checkUpdates"
                        text: qsTr("Check for updates…")
                        onTriggered: window.checkForUpdates()
                    }
                    MenuAct {
                        turns: true
                        objectName: "checkUpdatesAtStart"
                        command: "help.checkUpdatesAtStart"
                        text: qsTr("Check for updates at start")
                        chosen: updates.checkAtStart
                        onTurned: updates.checkAtStart = !updates.checkAtStart
                    }
                    AppMenuItem {
                        command: "help.about"
                        text: qsTr("About Ghostnote")
                        onTriggered: window.made(aboutDialogLoader).open()
                    }
                }
            }
        }

        SegmentedControl {
            objectName: "entryMode"
            parent: commandBar.topRow
            anchors.right: parent.right
            anchors.rightMargin: 10
            y: 1
            height: commandBar.menuRowHeight - 2
            visible: window.hasScore
            onNight: true
            sidePadding: 8
            labels: [qsTr("Replace"), qsTr("Insert")]
            symbols: ["M4 8 H19 L15 4 M20 16 H5 L9 20", Icons.plus]
            hints: [qsTr("Replace beat 2 with X: 1 X 3. Later beats stay in place."),
                    qsTr("Insert X before beat 2: 1 X 2 3. Later beats shift and may overfill the measure.")]
            currentIndex: score.insertMode ? 1 : 0
            onActivated: index => score.insertMode = index === 1
        }

        SongString {
            id: songString

            objectName: "songString"
            // Under the command bar for the Tab key, as a person reads it,
            // and drawn over the tool row (ADR-0235).
            z: 1
            width: parent.width
            document: score
            remember: window.rememberSettings
            visible: window.hasScore
            y: commandBar.height - height - 2
            enabled: window.hasScore
            position: audio.position
            duration: score.duration
            loopMarked: audio.loopMarked
            looping: audio.looping
            loopFrom: audio.loopFrom
            loopTo: audio.loopTo
            sections: score.playedSectionMarks
            onLoopMeasuresAdjusted: (first, last) => {
                const span = score.playedLoopSpan(first, last);
                if (span.length === 2 && audio.looping)
                    audio.setLoop(span[0], span[1]);
            }
            caretSeconds: window.hasScore && score.playedMeasures.count > 0
                          ? score.measureStart(score.caretMeasure) : -1
            marker: window.hasScore ? commandBar.playingMeasure : ""
            // Moved on the string, playback shows its cursor on the score.
            onSeekRequested: seconds => {
                scoreView.cursorParked = false;
                audio.seek(seconds);
            }
        }

        // The tool row: what typing uses at the left, what the score shows at
        // the right.
        Rectangle {
            id: toolRow

            objectName: "toolRow"

            /// What is left for the track picker once the tools have their
            /// room.
            readonly property real spare: width - entryBar.implicitWidth - 44

            y: commandBar.height
            width: parent.width
            height: Math.max(Theme.control, entryBar.implicitHeight) + (entryBar.small ? 6 : 12)
            visible: window.hasScore
            color: Theme.night

            EntryBar {
                id: entryBar

                objectName: "entryBar"
                remember: window.rememberSettings
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                document: score
                editor: caretEditor
                // Of the window's width, not the row's: they set the header's
                // height, and a new height gives the header its width again.
                roomy: window.width >= 1210
                compactVoices: window.width < 1040
                dimInactiveVoices: windowState.dimInactiveVoices
                onDimInactiveVoicesToggled: windowState.dimInactiveVoices = !windowState.dimInactiveVoices
                voiceColours: windowState.voiceColours
                onVoiceColoursToggled: windowState.voiceColours = !windowState.voiceColours
                // Tools for the caret: there is none before a staff is shown.
                enabled: score.caretPage >= 0
                opacity: enabled ? 1.0 : 0.38
                onMeasureRequested: scoreView.openMeasurePopupAtCaret()
                onChordRequested: scoreView.openChordPopupAtCaret()
                onTextRequested: scoreView.openTextPopupAtCaret()
                onLyricsRequested: window.toggleLyrics()
            }

            // The track the caret is in, or the one shown.
            HeadTrack {
                id: trackPicker

                readonly property int channel: Math.max(0, score.multiTrack ? score.caretTrack : score.track)

                objectName: "trackPicker"
                part: "picker"
                night: true
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                height: Theme.control
                squeezed: toolRow.spare < Theme.scaled(140)
                width: squeezed ? least : Math.min(wide, toolRow.spare)
                visible: score.trackNames.length > 1
                name: score.trackNames[channel] ?? ""
                names: score.trackNames
                path: Icons.instrument(score.tracks[channel]?.icon ?? "")
                hue: Theme.trackHue(channel)
                opened: trackMenu.opened
                onStepped: delta => {
                    const count = score.trackNames.length;
                    score.focusTrack((channel + delta + count) % count);
                }
                onListRequested: trackMenu.opened ? trackMenu.close() : trackMenu.openBy(trackPicker)
                onIconRequested: trackIcons.made().openFor(channel, trackPicker)

                LaterMenu {
                    id: trackMenu

                    sourceComponent: TrackMenu {
                        objectName: "trackPickerMenu"
                        document: score
                        channel: trackPicker.channel
                        onTrackRequested: track => score.focusTrack(track)
                        onIconRequested: track => trackIcons.made().openFor(track, trackPicker)
                    }
                }
                LaterMenu {
                    id: trackIcons

                    sourceComponent: TrackIconPicker {
                        document: window.score
                    }
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.nightLine
            }
        }

        // A tab for each song open, while there are two or more (ADR-0160).
        SongTabs {
            id: songTabs

            objectName: "songTabs"
            y: commandBar.height + (window.hasScore ? toolRow.height : 0)
            width: parent.width
            height: implicitHeight
            visible: documents.count > 1
            songs: documents
            onCloseRequested: index => {
                keyboard.writeField();
                documents.requestClose(index);
            }
        }
    }

    Item {
        id: content

        anchors.fill: parent

        WelcomePane {
            anchors.fill: parent
            anchors.leftMargin: (leftPanelRail.visible ? leftPanelRail.width : 0) + leftDock.width
            anchors.rightMargin: rightDock.width + (rightPanelRail.visible ? rightPanelRail.width : 0)
            anchors.bottomMargin: bottomDock.height
            opacity: window.hasScore ? 0.0 : 1.0
            visible: opacity > 0
            recentScores: recent.scores
            onOpenRequested: window.openScore()
            onNewRequested: window.newSong()
            onTemplateRequested: window.showSongTemplates("choose")
            onRecentRequested: file => window.openFiles([file])
            onForgetRequested: file => recent.remove(file)
            onClearRequested: recent.clear()

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }
        }

        // The left edge strip: a button for each panel docked at the left
        // (ADR-0421).
        PanelRail {
            id: leftPanelRail

            objectName: "leftPanelRail"
            side: "left"
            z: 2
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? bottomDock.top : parent.bottom
            anchors.left: parent.left
            visible: window.hasScore || panelLayout.left.panels.includes("tuner")
            layout: panelLayout
            place: panelLayout.left
            hasScore: window.hasScore
            tracksSeen: score.multiTrack ? score.visibleTrackCount : 1
            tracks: score.trackNames.length
            onToggleRequested: panel => window.railClicked(panel)
            onMenuRequested: (panel, button) => window.openPanelMenu(panel, button)
            onDragMoved: (panel, point) => window.panelDragged(panel, point)
            onDropped: (panel, point) => window.panelDropped(panel, point)
        }

        // The left of the score: the panel docked there that shows, at first
        // the note effects (ADR-0109). It slides in and the score makes room
        // for it; it is as wide as the panel it shows. Before the score for
        // the Tab key, as a person reads them, and drawn over it as it slides
        // (ADR-0235).
        Item {
            id: leftDock

            objectName: "leftDock"
            /// The panel it shows, or "".
            readonly property string panel: panelLayout.left.visiblePanel
            /// The one it showed last, which stays in it while it closes.
            readonly property string held: panelLayout.left.heldPanel
            readonly property real fullWidth: panelLayout.left.width
            /// How far it has slid in, from 0 to 1.
            property real slid: panel.length > 0 ? 1 : 0

            onHeldChanged: window.makePanel(held, leftLowerLoader)
            Component.onCompleted: window.makePanel(held, leftLowerLoader)

            z: 1
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? bottomDock.top : parent.bottom
            anchors.left: leftPanelRail.visible ? leftPanelRail.right : parent.left
            width: Math.round(slid * fullWidth)
            visible: width > 0
            clip: true

            Behavior on slid {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }

            Item {
                id: leftSlot

                objectName: "leftSlot"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                width: leftDock.fullWidth

                // The note effects (ADR-0109), wherever they dock.
                EffectsPalette {
                    id: palette

                    objectName: "effectsPanel"
                    parent: window.slotFor("note-effects")
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: window.widthOf("note-effects")
                    visible: window.panelVisible("note-effects")
                    document: score
                    editor: caretEditor
                    sound: audio
                    onMeasureRequested: scoreView.openMeasurePopupAtCaret()
                    onTextRequested: scoreView.openTextPopupAtCaret()
                    onLyricsRequested: window.toggleLyrics()
                    onChordRequested: scoreView.openChordPopupAtCaret()
                    onWideRequested: panelLayout.noteEffects.width = openWidth
                    onOpenedChanged: panelLayout.noteEffects.open = opened
                }

                // The tracks in view (ADR-0492), wherever they dock.
                Loader {
                    id: sightPaneLoader

                    objectName: "sightPaneLoader"
                    parent: window.slotFor("sight")
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: window.widthOf("sight")
                    active: false
                    visible: window.panelVisible("sight")
                    sourceComponent: SightPane {
                        objectName: "sightPane"
                        document: score
                        meters: meterHub
                        onCloseRequested: panelLayout.hide("sight")
                        onLaneRequested: (track, parameter) => window.showMixLane(track, parameter, -1)
                        onTold: message => toast.show(message)
                    }
                }

                PanelLoader {
                    id: leftLowerLoader

                    objectName: "leftLowerLoader"
                    anchors.fill: parent
                    tabs: window.lowerTabsAt(panelLayout.left)
                    panel: PanelNames.isLower(leftDock.held) ? leftDock.held : ""
                    visible: PanelNames.isLower(leftDock.held)
                    sourceComponent: lowerPanelComponent
                }
            }
        }
        // Beside the dock and not in it, where it would cover its scroll bar.
        SideEdge {
            anchors.left: leftDock.right
            anchors.bottom: leftDock.bottom
            dock: leftDock
            grows: 1
        }

        ScoreView {
            id: scoreView

            objectName: "scoreView"
            settings: windowState
            chordAudio: audio
            rememberChords: window.rememberSettings
            layoutMarks: window.layoutMarks
            noteTechniques: windowState.noteTechniques
            anchors.top: parent.top
            anchors.bottom: bottomDock.top
            anchors.left: leftDock.right
            anchors.right: rightDock.left
            document: score
            editor: caretEditor
            fillOnWriteAdvance: windowState.fillOnWriteAdvance
            showVoiceGaps: windowState.showVoiceGaps
            extendOnWriteAdvance: windowState.extendOnWriteAdvance
            dimInactiveVoices: windowState.dimInactiveVoices
            voiceColours: windowState.voiceColours
            // The cursor shows while playing and where playback stopped, until
            // the score is touched: then the caret marks the place (ADR-0173).
            cursorSeconds: audio.playingSong || audio.position > 0 ? audio.position : -1
            playing: audio.playingSong
            looping: audio.looping
            loopMarked: audio.loopMarked
            loopFrom: audio.loopFrom
            loopTo: audio.loopTo
            followCursor: true
            onSeekRequested: seconds => audio.seek(seconds)
            onSymbolSettingsRequested: symbol => window.made(preferencesDialogLoader).openSymbol(symbol)
            opacity: window.hasScore ? 1.0 : 0.0
            visible: opacity > 0 && !(lowerPanelState.overScore && bottomDock.rise >= bottomDock.above)

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }
        }

        // The lyrics as a sheet of lines, over the score while they are
        // written (ADR-0480). Made the first time it opens, then kept.
        Loader {
            id: lyricSheetLoader

            property bool shown: false

            objectName: "lyricSheetLoader"
            anchors.fill: scoreView
            active: false
            visible: shown
            sourceComponent: LyricSheetPane {
                objectName: "lyricSheet"
                document: score
                playback: audio
                remember: window.rememberSettings
                onPlaceRequested: seconds => scoreView.parkAt(seconds)
                onClosed: {
                    lyricSheetLoader.shown = false;
                    scoreView.forceActiveFocus();
                }
            }
        }

        // The lower panel: the tabs docked under the score (tracks, piano
        // roll, instrument, rig, effects; ADR-0265), or the panel moved there. It
        // takes the height the player gave it, leaving the score
        // Theme.scoreRoom.
        Item {
            id: bottomDock

            objectName: "bottomDock"
            readonly property string panel: lowerPanelState.shown ? panelLayout.bottom.chosen : ""
            property string held

            onPanelChanged: {
                if (panel.length > 0)
                    held = panel;
            }
            // Closed, the tabs come in steps once the window is painted: their
            // room is there from the first frame (START-1).
            function make() {
                if (!lowerPanelState.tucked) {
                    window.makePanel(held, lowerPanelLoader);
                } else if (PanelNames.isLower(held) && !lowerPanelLoader.active) {
                    lowerPanelLoader.asynchronous = true;
                    lowerPanelLoader.active = true;
                }
            }
            onHeldChanged: make()
            Component.onCompleted: held = panel

            Connections {
                target: lowerPanelState
                function onTuckedChanged() { bottomDock.make(); }
            }

            anchors.bottom: parent.bottom
            anchors.left: lowerPanelState.full ? parent.left : leftDock.right
            anchors.right: lowerPanelState.full ? parent.right : rightDock.left
            // Its height under the score, and what it takes over it: over the
            // folded score it covers it, and the score keeps its size.
            readonly property real resting: !lowerPanelState.shown ? 0
                                            : lowerPanelState.tucked ? Theme.panelRow : lowerPanelState.unfolded
            readonly property real above: lowerPanelState.overScore ? content.height - resting : 0
            property real tall: resting
            property real rise: above

            Behavior on tall {
                enabled: lowerPanelState.slides
                NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic }
            }
            Behavior on rise {
                enabled: lowerPanelState.slides
                NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic }
            }

            height: Math.round(tall)
            visible: lowerPanelState.shown

            // Made the first time it shows (START-1), then kept.
            PanelLoader {
                id: lowerPanelLoader

                objectName: "lowerPanelLoader"
                // It has its height at once while the dock slides, its foot
                // under the status bar, so that nothing in it moves.
                y: -Math.round(bottomDock.rise)
                width: parent.width
                height: lowerPanelState.tucked && bottomDock.height <= Theme.panelRow + 1 ? Theme.panelRow
                        : lowerPanelState.overScore || bottomDock.rise > 0 ? content.height : lowerPanelState.unfolded
                atBottom: true
                tabs: window.lowerTabsAt(panelLayout.bottom)
                panel: PanelNames.isLower(bottomDock.held) ? bottomDock.held : "piano-roll"
                visible: PanelNames.isLower(bottomDock.held)
                sourceComponent: lowerPanelComponent
            }

            // Another panel moved under the score, under an edge of its own.
            Item {
                id: bottomSlot

                objectName: "bottomSlot"
                anchors.fill: parent
                anchors.topMargin: 1
                visible: !PanelNames.isLower(bottomDock.held)
            }
            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
                visible: bottomSlot.visible
            }
            MouseArea {
                property real pressedAt: 0
                property real heightAtPress: 0

                z: 2
                width: parent.width
                height: 5
                visible: bottomSlot.visible
                cursorShape: Qt.SizeVerCursor
                onPressed: mouse => {
                    pressedAt = mapToItem(null, mouse.x, mouse.y).y;
                    heightAtPress = bottomDock.height;
                }
                onPositionChanged: mouse => {
                    if (pressed)
                        lowerPanelState.height = Math.max(lowerPanelState.least, Math.min(
                            Math.round(heightAtPress - (mapToItem(null, mouse.x, mouse.y).y
                                                        - pressedAt)),
                            content.height - Theme.scoreRoom));
                }
            }
        }
        Connections {
            target: lowerPanelState

            function onOpenChanged() {
                if (lowerPanelState.open && lowerPanelState.shown
                        && PanelNames.isLower(lowerPanelState.tab)) {
                    const panel = window.made(lowerPanelLoader);
                    if (panel)
                        panel.focusCaret();
                }
            }
        }

        // The right of the score: the panel docked there that shows, at
        // first the song panel or the tuner. It slides in and the score makes
        // room for it; it is as wide as the panel it shows.
        Item {
            id: rightDock

            objectName: "rightDock"
            /// The panel it shows, or "".
            readonly property string panel: panelLayout.right.visiblePanel
            /// The one it showed last, which stays in it while it closes.
            readonly property string held: panelLayout.right.heldPanel
            readonly property real fullWidth: panelLayout.right.width
            /// How far it has slid in, from 0 to 1. Only opening and closing
            /// slide: a change of the window's width changes the tuner's at
            /// once, so that it follows the window's edge.
            property real slid: panel.length > 0 ? 1 : 0

            onHeldChanged: window.makePanel(held, rightLowerLoader)
            Component.onCompleted: window.makePanel(held, rightLowerLoader)

            z: 1
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? bottomDock.top : parent.bottom
            anchors.right: rightPanelRail.visible ? rightPanelRail.left : parent.right
            width: Math.round(slid * fullWidth)
            visible: width > 0
            clip: true

            Behavior on slid {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }

            Item {
                id: rightSlot

                objectName: "rightSlot"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: rightDock.fullWidth

                // Made the first time it shows, then kept: the welcome pane
                // never shows it (START-1, ADR-0247).
                Loader {
                    id: songPaneLoader

                    objectName: "songPaneLoader"
                    parent: window.slotFor("song")
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: window.widthOf("song")
                    active: false
                    visible: window.panelVisible("song")
                    sourceComponent: SongPane {
                        objectName: "songPane"
                        document: score
                        onCloseRequested: window.showSongPane = false
                        onMeasureRequested: measure => commandPalette.goToMeasure(measure)
                        onLoopRequested: (first, last) => scoreView.loopMeasures(first, last)
                    }
                }

                Loader {
                    id: trackPaneLoader

                    objectName: "trackPaneLoader"
                    parent: window.slotFor("track")
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: window.widthOf("track")
                    active: false
                    visible: window.panelVisible("track")
                    sourceComponent: SongPane {
                        objectName: "trackPane"
                        document: score
                        tab: 1
                        onCloseRequested: panelLayout.hide("track")
                        meters: meterHub
                        playback: audio
                        onPlayedStrokesRequested: shown => windowState.playedStrokes = shown
                        onEffectsRequested: track => effectChain.showTrack(track)
                        onEffectOpenRequested: (track, effectId) => effectChain.showEffect(track, effectId)
                        onSendRequested: (track, bus) => effectChain.showSend(track, bus)
                        onMixLaneRequested: (track, parameter, measure) =>
                                                window.showMixLane(track, parameter, measure)
                    }
                }

                Loader {
                    id: chatPaneLoader
                    objectName: "chatPaneLoader"
                    parent: window.slotFor("chat")
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: window.widthOf("chat")
                    active: false
                    visible: window.panelVisible("chat")
                    // Kept once made; closed, it ends its conversation and what
                    // that runs.
                    readonly property bool wanted: window.hasScore && panelLayout.chat.open
                    onWantedChanged: {
                        if (wanted)
                            active = true;
                        else
                            item?.leave();
                    }
                    sourceComponent: ChatPane {
                        objectName: "chatPane"
                        songs: documents
                        transport: audio
                        onCloseRequested: panelLayout.chat.open = false
                        onScoreRequested: {
                            // From the panel's own window too.
                            window.requestActivate();
                            scoreView.forceActiveFocus(Qt.OtherFocusReason);
                        }
                        outside: outsideChat.item as ChatController
                        external: outsideChat.active
                        initialAskTools: outsideChat.rules
                        onRulesChangedByPlayer: tools => {
                            if (outsideSettings.item)
                                outsideSettings.item.askTools = tools;
                            else
                                outsideChat.temporaryTools = tools;
                        }
                        onExternalRequested: enabled => {
                            if (outsideSettings.item)
                                outsideSettings.item.enabled = enabled;
                            else
                                outsideChat.temporary = enabled;
                        }
                        onFileRequested: (action, format) => window.chatFile(action, format)
                    }
                }

                TunerPane {
                    id: tunerPane

                    objectName: "tunerPane"
                    parent: window.slotFor("tuner")
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: window.widthOf("tuner")
                    visible: window.panelVisible("tuner")
                    opened: window.showTuner
                    playback: audio
                    remember: window.rememberSettings
                    document: score
                    onCloseRequested: window.showTuner = false
                }

                PanelLoader {
                    id: rightLowerLoader

                    objectName: "rightLowerLoader"
                    anchors.fill: parent
                    tabs: window.lowerTabsAt(panelLayout.right)
                    panel: PanelNames.isLower(rightDock.held) ? rightDock.held : ""
                    visible: PanelNames.isLower(rightDock.held)
                    sourceComponent: lowerPanelComponent
                }
            }

            SideEdge {
                anchors.left: parent.left
                dock: rightDock
                grows: -1
            }
        }

        // The right edge strip: a button for each panel docked at the right,
        // at its top, and for each one docked under the score, at its bottom
        // (ADR-0421).
        PanelRail {
            id: rightPanelRail

            objectName: "rightPanelRail"
            side: "right"
            z: 2
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? bottomDock.top : parent.bottom
            anchors.right: parent.right
            visible: window.hasScore || panelLayout.right.panels.includes("tuner")
                     || panelLayout.bottom.panels.includes("tuner")
            layout: panelLayout
            place: panelLayout.right
            tracksSeen: leftPanelRail.tracksSeen
            tracks: leftPanelRail.tracks
            lowerPlace: panelLayout.bottom
            lowerTabs: lowerPanelState.shown && PanelNames.isLower(lowerPanelState.tab)
            hasScore: window.hasScore
            onToggleRequested: panel => window.railClicked(panel)
            onMenuRequested: (panel, button) => window.openPanelMenu(panel, button)
            onDragMoved: (panel, point) => window.panelDragged(panel, point)
            onDropped: (panel, point) => window.panelDropped(panel, point)
        }

        // Where a panel dragged near an edge, or away from them, would go.
        Rectangle {
            id: dropZone

            property string zone
            property point at
            readonly property real side: Math.min(Theme.scaled(420), content.width * 0.4)
            readonly property real wide: Math.min(Theme.scaled(720), content.width - 40)

            z: 9
            visible: zone.length > 0
            x: zone === "right" ? content.width - side - 4
               : zone === "window" ? Math.max(8, Math.min(at.x - 80, content.width - wide - 8)) : 4
            y: zone === "bottom" ? content.height * 0.62 - 4
               : zone === "window" ? Math.max(8, Math.min(at.y - 14, content.height - height - 8)) : 4
            width: zone === "bottom" ? content.width - 8 : zone === "window" ? wide : side
            height: zone === "bottom" ? content.height * 0.38
                    : zone === "window" ? Math.min(Theme.scaled(330), content.height - 16) : content.height - 8
            radius: Theme.radiusSheet
            color: Theme.accentWash
            border.color: Theme.accentInk
            border.width: 2

            Label {
                anchors.centerIn: parent
                text: dropZone.zone === "window" ? qsTr("In a window of its own") : PanelNames.placeTitle(dropZone.zone)
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.accentInk
            }
        }

        // A rail button or a tab being dragged, by the pointer.
        Rectangle {
            id: dragGhost

            property string panel

            z: 10
            width: ghostRow.width + 16
            height: Theme.toolSmall + 4
            radius: Theme.radiusSmall
            color: Theme.surface
            border.color: Theme.accentInk
            border.width: 1
            visible: panel.length > 0

            Row {
                id: ghostRow

                anchors.centerIn: parent
                spacing: 6

                TabIcon {
                    kind: PanelNames.kind(dragGhost.panel)
                    color: Theme.accentInk
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    tells: false
                    text: PanelNames.title(dragGhost.panel)
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                }
            }
        }

        // The lower panel, made for each edge and each window of its own
        // that holds one of its tabs (ADR-0421): the tabs docked there, the
        // one shown, and whether it is under the score.
        Component {
            id: lowerPanelComponent

            LowerPanel {
                id: lowerOfEdge

                readonly property PanelLoader host: parent as PanelLoader

                objectName: host && host.atBottom ? "lowerPanel" : "lowerPanelElsewhere"
                tabs: host ? host.tabs : []
                activeTab: host ? host.panel : ""
                atBottom: host !== null && host.atBottom
                docked: host === null || host.docked
                document: score
                Connections {
                    target: documents
                    function onCurrentLeaving() {
                        lowerOfEdge.letHiddenGo();
                    }
                }
                lanes: lowerLanes
                effects: effectChain
                rig: rigEditor
                meters: meterHub
                recordingController: recording
                dimInactiveVoices: windowState.dimInactiveVoices
                masterPosition: windowState.masterPosition
                onMasterPositionChosen: position => windowState.masterPosition = position
                onSettingsRequested: option => window.made(preferencesDialogLoader).openPreference(option)
                tracksRowHeight: windowState.tracksRowHeight
                onTracksRowHeightChosen: height => windowState.tracksRowHeight = height
                // A new layout already reveals the caret. In a multi-track score
                // or on the same part only the viewport needs to move.
                onRevealPartRequested: {
                    if (!playing && !score.busy)
                        scoreView.revealCaret(true);
                }
                drumKeys: audio.drumKeys
                drumMicrophones: audio.drumMicrophones
                onMicrophoneMoved: (controller, level) => audio.previewMicrophone(controller, level)
                onNoteAuditionRequested: (midi, ofKit) => caretEditor.caretOnDrums ? audio.auditionDrum(midi, ofKit)
                                                                                   : audio.auditionMidi(midi)
                onInstrumentNoteRequested: (midi, string, fret, rings, soft) => audio.auditionNote(midi, string, fret, rings, soft)
                cursorSeconds: audio.playingSong || audio.position > 0 ? audio.position : -1
                cursorSpeed: audio.positionSpeed
                playing: audio.playingSong
                loopFrom: audio.loopFrom
                loopTo: audio.looping || audio.loopMarked ? audio.loopTo : audio.loopFrom
                looping: audio.looping
                onLoopRequested: (from, to) => to > from ? audio.setLoop(from, to) : audio.clearLoop()
                onTabRequested: tab => panelLayout.show(tab)
                onMixLaneRequested: (track, parameter) => window.showMixLane(track, parameter, -1)
                onEffectsRequested: track => effectChain.showTrack(track)
                onTuningRequested: track => {
                    const pane = window.trackPane();
                    if (pane)
                        pane.openTuning(track);
                }
                onAddTrackRequested: window.openAddTrackDialog()
                onSeekRequested: seconds => audio.seek(seconds)
                onCloseRequested: panelLayout.hide(activeTab)
                onTabMenuRequested: (tab, button) => window.openPanelMenu(tab, button)
                menuShown: panelMenu.visible
                onTabDragged: (tab, point) => window.panelDragged(tab, point)
                onTabDropped: (tab, point) => window.panelDropped(tab, point)
                tabLook: windowState.lowerTabStyle
                foldLook: windowState.lowerFoldButton
                folded: atBottom && lowerPanelState.tucked
                onFoldRequested: folded => lowerPanelState.fold(folded)
                restHeight: !atBottom ? height : lowerPanelState.overScore ? content.height : lowerPanelState.unfolded
                scoreFolded: lowerPanelState.scoreFolded
                onScoreFoldRequested: folded => lowerPanelState.fill(folded)
                onHeightChosen: height => lowerPanelState.drag(height)
            }
        }

        // A window of its own for each panel taken into one (ADR-0421): made
        // as it goes into it, let go as it comes back.
        Instantiator {
            objectName: "panelWindows"
            model: panelLayout.names

            delegate: Instantiator {
                id: windowMaker

                required property string modelData

                active: panelLayout.panel(modelData).detached

                delegate: PanelWindow {
                    id: panelWindow

                    panel: windowMaker.modelData
                    layout: panelLayout
                    transientParent: window
                    lowerComponent: lowerPanelComponent
                    firstSize: panelLayout.firstSize(windowMaker.modelData)
                    firstCentre: content.mapToGlobal(content.width / 2, content.height / 2)
                    onLowerMade: panel => {
                        if (windowMaker.modelData === "piano-roll")
                            panelHosts.rollInWindow = panel as LowerPanel;
                    }
                    onHasKeyboardChanged: {
                        if (panelWindow.hasKeyboard)
                            keyboard.panel = panelWindow;
                        else if (keyboard.panel === panelWindow)
                            keyboard.panel = null;
                    }
                    Component.onCompleted: panelHosts.take(windowMaker.modelData, slot)
                    Component.onDestruction: {
                        panelHosts.take(windowMaker.modelData, null);
                        if (windowMaker.modelData === "piano-roll")
                            panelHosts.rollInWindow = null;
                    }
                }
            }
        }

        PanelMenu {
            id: panelMenu

            objectName: "panelMenu"
            layout: panelLayout
            wide: lowerPanelState.fullWidth
            tall: lowerPanelState.overScore
            onTallPicked: tall => lowerPanelState.fill(tall)
            onWidePicked: wide => lowerPanelState.fullWidth = wide
            onSettingsRequested: window.made(preferencesDialogLoader).openPreference("lowerTabStyle")
        }

        // Work on the workers that goes on long enough to be waited for. Most
        // layouts take a few tens of milliseconds: shown for them, the bar
        // would only flash, and its animation, which runs on the render
        // thread, held the frame that shows their pages for two vsyncs.
        ProgressBar {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            indeterminate: true
            visible: score.busy && !busyDelay.running

            // Starts with the work; the bar shows once it has run out.
            Timer {
                id: busyDelay

                interval: 300
                running: score.busy
            }
        }

        // Drop files anywhere to open them, each in a tab of its own.
        DropArea {
            id: drop

            anchors.fill: parent
            onEntered: drag => drag.accepted = drag.hasUrls
            onDropped: drop => {
                if (drop.hasUrls)
                    window.openFiles(drop.urls);
            }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: 16
            radius: Theme.radiusSheet
            color: Theme.accentWash
            border.color: Theme.accentInk
            border.width: 2
            opacity: drop.containsDrag ? 1.0 : 0.0
            visible: opacity > 0

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.quick
                }
            }

            Label {
                anchors.centerIn: parent
                text: qsTr("Drop to open")
                font.pixelSize: 20
                font.weight: Font.DemiBold
                color: Theme.accentInk
            }
        }

        // Errors and notices slide up from the bottom and go away by
        // themselves; a notice with details offers them.
        Rectangle {
            id: toast

            objectName: "toast"
            property string message
            property bool error: true
            property list<string> details
            /// What the button of a notice that offers one does, and its name.
            property var action: null
            property string actionText
            property string detailText
            property ScoreDocument saveTarget: null

            function resetAction() {
                saveTarget = null;
                detailText = qsTr("Details");
                actionText = "";
                action = null;
            }

            /// An error, in the danger colours.
            function show(text: string) {
                resetAction();
                message = text;
                error = true;
                details = [];
                shown = true;
                hideTimer.restart();
            }

            /// Something done, with `lines` to read on demand.
            function inform(text: string, lines: var) {
                resetAction();
                message = text;
                error = false;
                details = lines;
                shown = true;
                hideTimer.restart();
            }

            /// News, with a button named `button` that calls `act`.
            function offer(text: string, button: string, act: var) {
                resetAction();
                message = text;
                error = false;
                details = [];
                action = act;
                actionText = button;
                shown = true;
                hideTimer.restart();
            }

            property bool shown: false

            // Over the score, between the panels.
            x: Math.max(8, Math.min(parent.width - width - 8,
                                    Math.round(scoreView.x + (scoreView.width - width) / 2)))
            y: shown ? parent.height - height - 20 : parent.height + 8
            readonly property real available: Math.max(360, scoreView.width - 32)
            width: Math.min(available, toastRow.implicitWidth + 36)
            height: toastRow.implicitHeight + 20
            radius: Theme.radiusCard
            color: error ? Theme.dangerSurface : Theme.surface
            border.color: error ? Theme.danger : Theme.line
            visible: y < parent.height
            Accessible.role: Accessible.AlertMessage
            Accessible.name: message

            Elevation {
                radius: parent.radius
            }

            Behavior on y {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }

            Timer {
                id: hideTimer

                interval: toast.details.length > 0 || toast.action !== null ? 10000 : 6000
                onTriggered: {
                    if (toastHover.hovered || detailsButton.activeFocus || actionButton.activeFocus
                            || (detailsDialogLoader.item && detailsDialogLoader.item.visible))
                        restart();
                    else
                        toast.shown = false;
                }
            }

            // A sheet at the caret would cover a notice: it goes. An error stays.
            Connections {
                target: scoreView

                function onSheetOpenChanged() {
                    if (scoreView.sheetOpen && !toast.error)
                        toast.shown = false;
                }
            }

            HoverHandler { id: toastHover }
            // Clicking outside the actions dismisses the notice.
            MouseArea {
                anchors.fill: parent
                Accessible.ignored: true
                onClicked: toast.shown = false
            }

            RowLayout {
                id: toastRow

                anchors.centerIn: parent
                spacing: 12

                PlainLabel {
                    id: toastText

                    Layout.maximumWidth: Math.max(100, toast.available - 36
                                         - (detailsButton.visible ? detailsButton.implicitWidth + 12 : 0)
                                         - (actionButton.visible ? actionButton.implicitWidth + 12 : 0))
                    text: toast.message
                    wrapMode: Text.Wrap
                    color: toast.error ? Theme.dangerInk : Theme.ink
                }
                TextButton {
                    id: detailsButton

                    objectName: toast.action === null ? "toastButton" : "toastDetails"
                    visible: toast.details.length > 0
                    text: toast.detailText
                    onClicked: {
                        const dialog = window.made(detailsDialogLoader);
                        if (!dialog)
                            return;
                        dialog.title = toast.message;
                        dialog.lines = toast.details;
                        if (toast.action === null)
                            toast.shown = false;
                        dialog.open();
                    }
                }
                TextButton {
                    id: actionButton
                    objectName: toast.action !== null ? "toastButton" : "toastAction"
                    visible: toast.action !== null
                    text: toast.actionText
                    onClicked: {
                        const act = toast.action;
                        toast.shown = false;
                        if (act)
                            act();
                    }
                }
            }
        }
    }

    footer: StatusBar {
        objectName: "statusBar"
        visible: window.hasScore
        document: score
        exporter: documents.audioExporter
        editor: caretEditor
        view: scoreView
        audio: audio
        onLayoutSettingsRequested: window.made(layoutSettingsDialogLoader).open()
        onImportWarningsRequested: {
            // Text tablature shows its guesses beside the options that fix them.
            if (score.readable) {
                window.made(readingOptionsDialogLoader).open();
                return;
            }
            const dialog = window.made(detailsDialogLoader);
            if (!dialog)
                return;
            dialog.title = qsTr("What opening the file changed or left out");
            dialog.lines = score.importWarnings;
            dialog.open();
        }
        onLayoutIssuesRequested: window.showLayoutIssues()
        onMeasureIssuesRequested: window.showMeasureIssues()
    }

    // The keys of every command (ADR-0202): a Shortcut for each menu item
    // that names one, with the keys the key map gives it, running the item
    // while it can run. They are matched in the panels' own windows too, which
    // belong to this one (ADR-0421); what they open here takes the keyboard.
    // Held down, the Layout menu's keys repeat through the layout lane, which
    // lays out only the newest request (ADR-0110, ADR-0152).
    Instantiator {
        objectName: "commandKeys"
        model: window.commandItems

        delegate: Shortcut {
            required property AppMenuItem modelData

            sequences: KeyMap.sequences[modelData.command] ?? []
            enabled: modelData.enabled && modelData.shown && !keyboard.inPanelPopup
            onActivated: {
                keyboard.writeField();
                modelData.triggered();
            }
        }
    }
    // With nothing to undo its key still gives back what the hand is dragging,
    // which would be written over what can be redone.
    Shortcut {
        sequences: KeyMap.sequences["edit.undo"] ?? []
        enabled: window.hasScore && !score.canUndo && !keyboard.inPanelPopup
        onActivated: score.undo()
    }

    // In the order they are most used. The other dialogs open at once unmade.
    MakeAhead {
        objectName: "makeAhead"
        on: window.makeAhead && window.hasScore && window.visible
            && window.visibility !== Window.Minimized
        busy: score.busy || audio.playingSong
        song: window.score
        room: Qt.size(window.width, window.height)
        steps: [
            () => lowerPanelState.tab.length > 0 ? lowerPanelLoader : null,
            () => lowerPanelLoader.item?.paneAhead("tracks"),
            () => lowerPanelLoader.item?.paneAhead("effects"),
            () => lowerPanelLoader.item?.makeMore(),
            () => audio.prepareOutput(),
            () => songPaneLoader,
            () => trackPaneLoader,
            () => sightPaneLoader,
            () => addTrackDialogLoader,
            () => preferencesDialogLoader,
            () => preferencesDialogLoader.item?.makeMore(),
            () => scoreView.chordExplorerLoader
        ]
    }
}
