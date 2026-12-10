// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import Ghostnote.App

ApplicationWindow {
    id: window

    /// Files to open at start, each in a tab of its own (from the command line).
    property list<url> initialFiles
    /// Open the tuner at start (from the command line).
    property bool showTuner: false
    /// The song panel at the right of the score, where the tuner also docks:
    /// one of the two at a time.
    property alias showSongPane: windowState.songPane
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
    /// SFZ instruments for the guitars and the basses (from the command line).
    property string initialGuitarSfz
    property string initialBassSfz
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
    /// How long after a digit a second one makes a two-digit fret, in
    /// milliseconds; 0 until another key. Given to the song shown.
    property alias secondDigit: windowState.secondDigit
    /// Whether a click on a staff of notation puts a note (ADR-0200), in every
    /// song shown; off, a click places the caret. Not kept from one run to
    /// the next: a way of working turned on for a while.
    property bool notesByClick: false

    onHasScoreChanged: {
        if (hasScore && showTuning) {
            showTuning = false;
            showSongPane = true;
            window.songPane().openTuning(0);
        }
        keepOneSide(true);
    }
    property bool closing: false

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
        KeyMap.remember = rememberSettings;
        commandItems = commandsOf(menuBar);
        // The tuner is not kept, and it shares the dock with the song panel:
        // with it asked for, the panel stays as the command line has it.
        const songPaneAsked = showSongPane;
        windowState.remember = rememberSettings || windowStateFile.length > 0;
        if (showTuner)
            showSongPane = songPaneAsked;
        restoreWindowState();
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
                || initialBassSfz.length > 0) {
            if (initialSoundFont.length > 0)
                audio.setSoundFont(initialSoundFont);
            if (initialGuitarSfz.length > 0)
                audio.setSfz("guitars", initialGuitarSfz);
            if (initialBassSfz.length > 0)
                audio.setSfz("basses", initialBassSfz);
        } else if (rememberSettings) {
            audio.restoreSound();
        }
        const recoverable = documents.recoverable();
        if (recoverable.length > 0) {
            const dialog = made(recoveryDialogLoader);
            if (dialog)
                dialog.offer(recoverable);
        }
    }

    onClosing: close => {
        if (closing || !documents.unsaved)
            return;
        close.accepted = false;
        documents.requestCloseAll();
    }

    /// Closes the song shown, asking first whether to save its changes.
    function closeSong() {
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

    /// What `loader` makes, made now if it has not been yet (START-1).
    function made(loader: Loader): QtObject {
        loader.active = true;
        return loader.status === Loader.Ready ? loader.item : null;
    }

    /// The lower panel, made now if it has not been yet (START-1).
    function lowerPanel(): LowerPanel {
        return made(lowerPanelLoader) as LowerPanel;
    }

    /// Shows or hides lane `lane` of the lower panel; a lane shown opens the
    /// panel on the piano roll tab.
    function toggleLane(lane: string) {
        const on = !lowerLanes.shownLanes.includes(lane);
        lowerLanes.show(lane, on);
        if (on) {
            lowerPanelState.tab = "piano-roll";
            lowerPanelState.open = true;
        }
    }

    /// The song panel, made now if it has not been yet (START-1).
    function songPane(): SongPane {
        return made(songPaneLoader) as SongPane;
    }

    function toggleTuner() {
        showTuner = !showTuner;
    }

    /// Puts back what other modules own and decide: the effects palette, the
    /// lanes, the themes and the zoom (ADR-0137, ADR-0406), then keeps them in
    /// `windowState` as they change. The panels and the view's choices live in
    /// `windowState` itself and are bound to it where they show.
    function restoreWindowState() {
        if (windowState.restored) {
            palette.opened = windowState.effects;
            lowerLanes.state = windowState.lowerLanes;
            effectChain.view = windowState.lowerEffect;
            Themes.lightTheme = windowState.lightTheme;
            Themes.darkTheme = windowState.darkTheme;
            Themes.appearance = windowState.appearance;
            Themes.lightThemePage = windowState.lightThemePage;
            Themes.darkThemePage = windowState.darkThemePage;
            scoreView.fit = windowState.zoomFit;
            if (windowState.zoomFit.length === 0)
                scoreView.putZoom(windowState.zoom);
        }
        windowState.effects = Qt.binding(() => palette.opened);
        windowState.lowerLanes = Qt.binding(() => lowerLanes.state);
        windowState.lowerEffect = Qt.binding(() => effectChain.view);
        windowState.appearance = Qt.binding(() => Themes.appearance);
        windowState.lightTheme = Qt.binding(() => Themes.lightTheme);
        windowState.darkTheme = Qt.binding(() => Themes.darkTheme);
        windowState.lightThemePage = Qt.binding(() => Themes.lightThemePage);
        windowState.darkThemePage = Qt.binding(() => Themes.darkThemePage);
        windowState.zoomFit = Qt.binding(() => scoreView.fit);
        windowState.zoom = Qt.binding(() => scoreView.zoom);
    }

    /// In a window without room for both sides, closes the palette when
    /// `right` is the side to keep, and the right panel otherwise.
    function keepOneSide(right: bool) {
        if (roomy || !hasScore || !palette.opened || !(showTuner || showSongPane))
            return;
        if (right) {
            palette.opened = false;
        } else {
            showSongPane = false;
            showTuner = false;
        }
    }

    // The song panel and the tuner share the right of the score.
    onShowSongPaneChanged: {
        if (!showSongPane)
            return;
        showTuner = false;
        keepOneSide(true);
    }
    onShowTunerChanged: {
        if (!showTuner)
            return;
        showSongPane = false;
        keepOneSide(true);
    }
    onRoomyChanged: keepOneSide(true)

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

    /// The menu items that name a command (ADR-0202), whose keys run them.
    property list<AppMenuItem> commandItems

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
            first = score.measureAt(audio.loopFrom);
            last = Math.max(first,
                            score.measureAt(Math.max(audio.loopFrom, audio.loopTo - 0.001)));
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
        if (score.savesInPlace)
            score.save(score.source);
        else
            saveAs(score);
    }

    function saveAs(document) {
        saveDialog.document = document;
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
    /// MIDI guitars send them (ADR-0258).
    function exportMidi(stringChannels) {
        midiDialog.stringChannels = stringChannels;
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
        onFailed: message => toast.show(message)
        onPromptUnsaved: {
            const dialog = made(unsavedDialogLoader);
            if (dialog)
                dialog.open();
        }
        onSavePathRequested: document => saveAs(document)
        onReadyToQuit: {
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
    // Typing goes into the song shown, at the window's pace.
    Binding {
        target: window.score
        property: "secondDigitTime"
        value: window.secondDigit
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
    WindowState {
        id: windowState

        appWindow: window
        settingsFile: window.windowStateFile
    }

    // The lower panel (ADR-0265): whether it is open (View > Piano roll,
    // `--lower-panel`), the height the player gave it and whether it shows.
    // Kept here and not as properties of the window: QML marks the window's
    // signals it is bound to in a mask of 64 bits, and one more signal on the
    // window can share a bit with one the render thread emits each frame, which
    // would then wake the interface thread every frame (the smoke test checks).
    QtObject {
        id: lowerPanelState

        objectName: "lowerPanelState"

        property alias open: windowState.lowerPanel
        property alias height: windowState.lowerPanelHeight
        property alias tab: windowState.lowerTab
        /// It spans the window, under the palette and the right dock.
        property alias fullWidth: windowState.lowerPanelFullWidth
        /// It is open, there is a song, and the score keeps Theme.scoreRoom
        /// over it: in a short window it gives way to the score.
        readonly property bool shown: open && window.hasScore
                                      && content.height - Theme.scoreRoom >= Theme.panelRow
                                      + Theme.ruler + 56
        /// It is shown and spans the window: the palette, the right dock and
        /// the rails end at its top.
        readonly property bool full: shown && fullWidth

        function toggle() {
            const opening = !open;
            open = opening;
            if (opening && !shown)
                toast.show(qsTr("Make the window taller to show the lower panel."));
        }

        function toggleTab(target: string) {
            if (!open) {
                tab = target;
                open = true;
                if (!shown)
                    toast.show(qsTr("Make the window taller to show the lower panel."));
            } else if (tab !== target) {
                tab = target;
            } else {
                open = false;
            }
        }
    }

    // The lower panel's lanes (ADR-0265), kept with the window whether the
    // panel has been made or not.
    LowerLanes {
        id: lowerLanes

        objectName: "laneSet"
    }

    // The chain of effects the Effects tab and Sound > Effects edit
    // (ADR-0413), kept with the window whether the panel has been made or
    // not; Main's QtObjects keep it off the window's signals.
    EffectChainEditor {
        id: effectChain

        objectName: "effectChain"
        document: score

        /// Shows the chain in the lower panel, on its Effects tab.
        function show() {
            lowerPanelState.tab = "effects";
            if (!lowerPanelState.open)
                lowerPanelState.toggle();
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

    CaretEditor {
        id: caretEditor

        document: score
    }

    // A foot pedal through MIDI (ADR-0199): its presses play, pause and turn
    // the pages, as Space, Page Down and Page Up do.
    PedalController {
        id: footPedal

        remember: window.rememberSettings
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
        onErrorMessageChanged: {
            if (errorMessage.length > 0)
                toast.show(errorMessage);
        }
    }

    /// "m:ss" for a number of seconds.
    function clock(seconds: real): string {
        const whole = Math.max(0, Math.floor(seconds));
        const rest = whole % 60;
        return Math.floor(whole / 60) + ":" + (rest < 10 ? "0" : "") + rest;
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
                scoreView.openLyricsPopupAtCaret();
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

        /// "guitars" or "basses": the tracks the instrument chosen plays.
        property string tracks: "guitars"

        title: tracks === "guitars" ? qsTr("Choose an SFZ instrument for the guitars")
                                    : qsTr("Choose an SFZ instrument for the basses")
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

        title: stringChannels ? qsTr("Export the song as MIDI, a channel a string")
                              : qsTr("Export the song as MIDI")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("MIDI files (*.mid *.midi)")]
        defaultSuffix: "mid"
        onAccepted: score.exportMidi(selectedFile, stringChannels)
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
            width: Math.min(420, window.width - 48)
            modal: true
            title: qsTr("Save the loop")
            standardButtons: Dialog.Save | Dialog.Cancel
            onOpened: {
                loopNameField.selectAll();
                loopNameField.forceActiveFocus();
            }
            onAccepted: score.saveLoop(loopNameField.text, first, last)

            ColumnLayout {
                width: saveLoopDialog.availableWidth
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Measures %1 to %2, by the name:")
                          .arg(saveLoopDialog.first + 1).arg(saveLoopDialog.last + 1)
                    wrapMode: Text.Wrap
                    color: Theme.inkSoft
                }
                Field {
                    id: loopNameField

                    objectName: "loopNameField"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Solo, slow part…")
                    onAccepted: saveLoopDialog.accept()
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
                documents.discardClosing();
            }
            onRejected: documents.cancelClosing()

            PlainLabel {
                width: unsavedDialog.availableWidth
                text: qsTr("“%1” has changes that are not saved.").arg(score.title)
                wrapMode: Text.Wrap
                color: Theme.ink
            }
        }
    }

    // Every command by name, with its keys (ADR-0135): Ctrl+E, as in other
    // tablature editors, or Ctrl+Shift+P.
    CommandPalette {
        id: commandPalette

        menus: menuBar
        document: score
        editor: caretEditor
        playback: audio
        view: scoreView
        remember: window.rememberSettings
        top: commandBar.height + 8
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
                    recoveryDialogLoader.item.settled(file, recovered);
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
            width: Math.min(460, window.width - 48)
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
                        return qsTr("This clears %1.").arg(parts.join(", "));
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
            width: parent.width
            document: score
            playback: audio
            hasScore: window.hasScore
            onOpenRequested: window.openScore()
            onSaveRequested: window.save()
            onCommandsRequested: commandPalette.show("")

            /// Opens the menu named `name` (file, edit, view, layout, sound, help).
            function openMenu(name: string) {
                const at = ["file", "edit", "view", "layout", "sound", "help"].indexOf(name);
                if (at >= 0)
                    menuBar.itemAt(at).triggered();
            }

            menus: AppMenuBar {
                id: menuBar

                AppMenu {
                    objectName: "fileMenu"
                    title: qsTr("&File")

                    AppMenuItem {
                        command: "file.new"
                        text: qsTr("New song")
                        onTriggered: window.newSong()
                    }
                    AppMenuItem {
                        command: "file.open"
                        text: qsTr("Open…")
                        onTriggered: window.openScore()
                    }
                    AppMenu {
                        id: recentMenu

                        title: qsTr("Open recent")
                        enabled: recent.scores.length > 0

                        Instantiator {
                            model: recent.scores

                            delegate: AppMenuItem {
                                required property var modelData

                                text: modelData.name
                                onTriggered: window.openFiles([modelData.url])
                            }
                            onObjectAdded: (index, object) => recentMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => recentMenu.removeItem(object)
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            text: qsTr("Clear the list")
                            onTriggered: recent.clear()
                        }
                    }
                    AppMenuItem {
                        objectName: "closeSongItem"
                        command: "file.close"
                        text: qsTr("Close song")
                        enabled: window.hasScore || documents.count > 1
                        onTriggered: window.closeSong()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "file.save"
                        text: qsTr("Save")
                        enabled: window.hasScore && (score.modified || !score.savesInPlace)
                        onTriggered: window.save()
                    }
                    AppMenuItem {
                        command: "file.saveAs"
                        text: qsTr("Save as…")
                        enabled: window.hasScore
                        onTriggered: window.saveAs(score, null)
                    }
                    AppMenuSeparator {}
                    AppMenu {
                        objectName: "exportMenu"
                        title: qsTr("Export")
                        enabled: window.hasScore

                        AppMenuItem {
                            command: "file.exportPdf"
                            // The score as shown, on A4 pages (ADR-0074).
                            text: qsTr("Export as PDF…")
                            enabled: window.hasScore
                            onTriggered: window.exportPdf()
                        }
                        AppMenuItem {
                            command: "file.exportMusicXml"
                            text: qsTr("Export as MusicXML…")
                            enabled: window.hasScore
                            onTriggered: window.exportMusicXml()
                        }
                        AppMenuItem {
                            command: "file.exportMidi"
                            text: qsTr("Export as MIDI…")
                            enabled: window.hasScore
                            onTriggered: window.exportMidi(false)
                        }
                        AppMenuItem {
                            command: "file.exportMidiStrings"
                            // Each guitar's strings on a channel of their own,
                            // bends and slides as pitch bend (ADR-0258).
                            text: qsTr("Export as MIDI, a channel a string…")
                            enabled: window.hasScore
                            onTriggered: window.exportMidi(true)
                        }
                        AppMenuItem {
                            command: "file.exportAudioNow"
                            // Simple first (ADR-0252): the whole song beside its
                            // file, as the mixer has it, in the format chosen last.
                            // One at a time: the status bar stops the one rendered.
                            text: qsTr("Export as audio (%1)").arg(window.audioFormatName(audio.audioFormat))
                            enabled: window.hasScore && !score.audioExporting
                            onTriggered: audio.exportAudioNow()
                        }
                        AppMenuItem {
                            command: "file.exportAudio"
                            // In depth: a range, the rate, stems, the master's
                            // chain, normalising.
                            text: qsTr("Export as audio…")
                            enabled: window.hasScore && !score.audioExporting
                            onTriggered: window.exportAudio()
                        }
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

                    AppMenuItem {
                        command: "edit.undo"
                        text: score.canUndo ? qsTr("Undo %1").arg(score.undoName) : qsTr("Undo")
                        enabled: score.canUndo
                        onTriggered: score.undo()
                    }
                    AppMenuItem {
                        command: "edit.redo"
                        text: score.canRedo ? qsTr("Redo %1").arg(score.redoName) : qsTr("Redo")
                        enabled: score.canRedo
                        onTriggered: score.redo()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "edit.copy"
                        text: qsTr("Copy the measures")
                        enabled: window.hasScore
                        onTriggered: score.copy()
                    }
                    AppMenuItem {
                        command: "edit.paste"
                        text: qsTr("Paste over")
                        enabled: window.hasScore && score.canPaste
                        onTriggered: window.edit(() => score.paste(false))
                    }
                    AppMenuItem {
                        command: "edit.pasteAsNew"
                        text: qsTr("Paste as new measures")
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
                        enabled: window.hasScore && score.readable
                        onTriggered: window.made(readingOptionsDialogLoader).open()
                    }
                    AppMenuItem {
                        command: "edit.selectAll"
                        text: qsTr("Select every measure")
                        enabled: window.hasScore
                        onTriggered: score.selectAll()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "edit.insertMeasure"
                        text: qsTr("Insert a measure")
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.insertMeasure(false))
                    }
                    AppMenuItem {
                        command: "edit.deleteMeasure"
                        text: qsTr("Delete the measure")
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.removeMeasure())
                    }
                    AppMenuItem {
                        objectName: "insertModeItem"
                        command: "edit.insertMode"
                        text: qsTr("Insert mode")
                        enabled: window.hasScore
                        chosen: window.hasScore && score.insertMode
                        onTriggered: score.insertMode = !score.insertMode
                    }
                    AppMenuItem {
                        objectName: "notesByClickItem"
                        command: "edit.notesByClick"
                        text: qsTr("Notes by click")
                        enabled: window.hasScore
                        chosen: window.hasScore && window.notesByClick
                        onTriggered: window.notesByClick = !window.notesByClick
                    }
                    AppMenu {
                        // For whoever types slowly: a longer time, or none,
                        // the digits making one fret until another key.
                        objectName: "secondDigitMenu"
                        title: qsTr("Second digit of a fret")

                        AppMenuItem {
                            command: "edit.secondDigitShort"
                            text: qsTr("Within 0.7 seconds")
                            chosen: window.secondDigit === 700
                            onTriggered: window.secondDigit = 700
                        }
                        AppMenuItem {
                            command: "edit.secondDigitLong"
                            text: qsTr("Within 1.5 seconds")
                            chosen: window.secondDigit === 1500
                            onTriggered: window.secondDigit = 1500
                        }
                        AppMenuItem {
                            command: "edit.secondDigitUntilKey"
                            text: qsTr("Until another key")
                            chosen: window.secondDigit === 0
                            onTriggered: window.secondDigit = 0
                        }
                    }
                    AppMenuItem {
                        objectName: "fillRestsItem"
                        command: "edit.fillWithRests"
                        text: qsTr("Fill with rests")
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.fillWithRests())
                    }
                    AppMenuItem {
                        objectName: "chooseFretsItem"
                        command: "edit.chooseFrets"
                        text: qsTr("Choose strings and frets")
                        enabled: score.caretPage >= 0
                        onTriggered: window.edit(() => score.chooseFrets())
                    }
                    AppMenuItem {
                        command: "edit.measureIssues"
                        text: qsTr("Measures that do not add up…")
                        enabled: window.hasScore && score.measureIssueCount > 0
                        onTriggered: window.showMeasureIssues()
                    }
                    AppMenu {
                        objectName: "voicesMenu"
                        title: qsTr("Voices")

                        AppMenuItem {
                            objectName: "swapVoices12Item"
                            command: "edit.swapVoices12"
                            text: qsTr("Swap voices 1 and 2")
                            enabled: score.caretPage >= 0 && ((score.caretOccupiedVoices & 3) !== 0)
                            onTriggered: window.edit(() => score.swapVoices(1, 2))
                        }
                        AppMenuItem {
                            objectName: "clearVoiceItem"
                            command: "edit.clearVoice"
                            text: qsTr("Clear current voice")
                            enabled: score.caretPage >= 0
                                     && ((score.caretOccupiedVoices & (1 << (score.caretVoice - 1))) !== 0)
                            onTriggered: window.edit(() => score.clearCaretVoice())
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "edit.measure"
                        text: qsTr("Measure…")
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openMeasurePopupAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.chord"
                        text: qsTr("Chord symbol…")
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openChordPopupAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.text"
                        text: qsTr("Text…")
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openTextPopupAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.lyrics"
                        text: qsTr("Lyrics…")
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openLyricsPopupAtCaret()
                    }
                    AppMenuItem {
                        command: "edit.mix"
                        text: qsTr("Volume and pan here…")
                        enabled: score.caretPage >= 0
                        onTriggered: scoreView.openMixPopupAtCaret()
                    }
                    AppMenu {
                        objectName: "pianoRollMenu"
                        title: qsTr("Piano roll")

                        AppMenuItem {
                            command: "roll.previousNote"
                            text: qsTr("Previous note")
                            enabled: window.hasScore
                            onTriggered: score.navigateRollNote(ScoreDocument.RollDirection.Left,
                                                                false)
                        }
                        AppMenuItem {
                            command: "roll.nextNote"
                            text: qsTr("Next note")
                            enabled: window.hasScore
                            onTriggered: score.navigateRollNote(ScoreDocument.RollDirection.Right,
                                                                false)
                        }
                        AppMenuItem {
                            command: "roll.higherNote"
                            text: qsTr("Higher note")
                            enabled: window.hasScore
                            onTriggered: score.navigateRollNote(ScoreDocument.RollDirection.Up,
                                                                false)
                        }
                        AppMenuItem {
                            command: "roll.lowerNote"
                            text: qsTr("Lower note")
                            enabled: window.hasScore
                            onTriggered: score.navigateRollNote(ScoreDocument.RollDirection.Down,
                                                                false)
                        }
                        AppMenuItem {
                            command: "roll.extendPrevious"
                            text: qsTr("Extend selection to previous note")
                            enabled: window.hasScore
                            onTriggered: score.navigateRollNote(ScoreDocument.RollDirection.Left,
                                                                true)
                        }
                        AppMenuItem {
                            command: "roll.extendNext"
                            text: qsTr("Extend selection to next note")
                            enabled: window.hasScore
                            onTriggered: score.navigateRollNote(ScoreDocument.RollDirection.Right,
                                                                true)
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.moveEarlier"
                            text: qsTr("Move earlier")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => {
                                const lane = lowerPanelLoader.item
                                    ? lowerPanelLoader.item.notesLaneItem : null;
                                if (lane)
                                    lane.moveSelectionByGrid(-1);
                                else
                                    score.moveRollSelectionTime(-1);
                            })
                        }
                        AppMenuItem {
                            command: "roll.moveLater"
                            text: qsTr("Move later")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => {
                                const lane = lowerPanelLoader.item
                                    ? lowerPanelLoader.item.notesLaneItem : null;
                                if (lane)
                                    lane.moveSelectionByGrid(1);
                                else
                                    score.moveRollSelectionTime(1);
                            })
                        }
                        AppMenuItem {
                            command: "roll.shorten"
                            text: qsTr("Shorten note")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => {
                                const lane = lowerPanelLoader.item
                                    ? lowerPanelLoader.item.notesLaneItem : null;
                                if (lane)
                                    lane.resizeSelectionByGrid(-1);
                                else
                                    score.resizeRollSelectionBy(-1);
                            })
                        }
                        AppMenuItem {
                            command: "roll.lengthen"
                            text: qsTr("Lengthen note")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => {
                                const lane = lowerPanelLoader.item
                                    ? lowerPanelLoader.item.notesLaneItem : null;
                                if (lane)
                                    lane.resizeSelectionByGrid(1);
                                else
                                    score.resizeRollSelectionBy(1);
                            })
                        }
                        AppMenuItem {
                            command: "roll.transposeUp"
                            text: qsTr("Transpose up")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => score.transposeSelection(1))
                        }
                        AppMenuItem {
                            command: "roll.transposeDown"
                            text: qsTr("Transpose down")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => score.transposeSelection(-1))
                        }
                        AppMenuItem {
                            command: "roll.stringUp"
                            text: qsTr("Move to string above")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => score.shiftRollString(true))
                        }
                        AppMenuItem {
                            command: "roll.stringDown"
                            text: qsTr("Move to string below")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => score.shiftRollString(false))
                        }
                        AppMenuItem {
                            command: "roll.delete"
                            text: qsTr("Delete note")
                            enabled: window.hasScore
                            onTriggered: window.edit(() => score.removeRollSelection())
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.velocityUp"
                            text: qsTr("Raise velocities (+10)")
                            enabled: window.hasScore
                            onTriggered: score.offsetSelectedVelocities(10)
                        }
                        AppMenuItem {
                            command: "roll.velocityDown"
                            text: qsTr("Lower velocities (-10)")
                            enabled: window.hasScore
                            onTriggered: score.offsetSelectedVelocities(-10)
                        }
                        AppMenuItem {
                            command: "roll.scaleVelocitiesUp"
                            text: qsTr("Scale velocities up (110%)")
                            enabled: window.hasScore
                            onTriggered: score.scaleSelectedVelocities(110)
                        }
                        AppMenuItem {
                            command: "roll.scaleVelocitiesDown"
                            text: qsTr("Scale velocities down (90%)")
                            enabled: window.hasScore
                            onTriggered: score.scaleSelectedVelocities(90)
                        }
                        AppMenuItem {
                            command: "roll.resetVelocity"
                            text: qsTr("Reset velocities to dynamics")
                            enabled: window.hasScore && score.hasCustomSelectedVelocity
                            onTriggered: score.resetSelectedVelocities()
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.togglePlayedMode"
                            text: qsTr("Edit played timing")
                            enabled: window.hasScore
                            chosen: lowerLanes.playedMode
                            onTriggered: lowerLanes.playedMode = !lowerLanes.playedMode
                        }
                        AppMenuItem {
                            command: "roll.resetTiming"
                            text: qsTr("Reset played timing to notation")
                            enabled: window.hasScore && score.hasCustomSelectedTiming
                            onTriggered: score.resetSelectedTiming()
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "roll.quantize"
                            text: qsTr("Quantize played starts")
                            enabled: window.hasScore
                            onTriggered: score.quantizePlayedStarts(1, lowerLanes.quantizeGridDen,
                                                                    lowerLanes.quantizeStrength,
                                                                    lowerLanes.quantizeSwing)
                        }
                        AppMenuItem {
                            command: "roll.humanize"
                            text: qsTr("Humanize notes")
                            enabled: window.hasScore
                            onTriggered: score.humanizeSelectedNotes(lowerLanes.humanizeAmount)
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "keysItem"
                        command: "edit.keys"
                        text: qsTr("Keys…")
                        onTriggered: window.made(keysDialogLoader).open()
                    }
                }

                AppMenu {
                    objectName: "viewMenu"
                    title: qsTr("&View")

                    AppMenuItem {
                        command: "view.notation"
                        text: qsTr("Notation")
                        enabled: window.hasScore
                        chosen: window.hasScore && (score.view === ScoreDocument.Standard
                                                    || !score.hasTablature)
                        onTriggered: score.view = ScoreDocument.Standard
                    }
                    AppMenuItem {
                        command: "view.tablature"
                        text: qsTr("Tablature")
                        enabled: window.hasScore && score.hasTablature
                        chosen: enabled && score.view === ScoreDocument.Tablature
                        onTriggered: score.view = ScoreDocument.Tablature
                    }
                    AppMenuItem {
                        command: "view.both"
                        text: qsTr("Both")
                        enabled: window.hasScore && score.hasTablature
                        chosen: enabled && score.view === ScoreDocument.Both
                        onTriggered: score.view = ScoreDocument.Both
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "view.page"
                        text: qsTr("Page view")
                        enabled: window.hasScore
                        chosen: window.hasScore && !window.continuous
                        onTriggered: window.continuous = false
                    }
                    AppMenuItem {
                        command: "view.continuous"
                        text: qsTr("Continuous view")
                        enabled: window.hasScore
                        chosen: window.hasScore && window.continuous
                        onTriggered: window.continuous = true
                    }
                    AppMenuSeparator {}
                    // The themes (ADR-0288): the window light or dark as the
                    // system is or whatever it is, the theme kept for each
                    // kind, and the dark page.
                    AppMenu {
                        objectName: "themeMenu"
                        title: qsTr("Theme")

                        AppMenuItem {
                            command: "view.themeSystem"
                            text: qsTr("Like the system")
                            chosen: Themes.appearance === "system"
                            onTriggered: Themes.appearance = "system"
                        }
                        AppMenuItem {
                            command: "view.themeLight"
                            text: qsTr("Light")
                            chosen: Themes.appearance === "light"
                            onTriggered: Themes.appearance = "light"
                        }
                        AppMenuItem {
                            command: "view.themeDark"
                            text: qsTr("Dark")
                            chosen: Themes.appearance === "dark"
                            onTriggered: Themes.appearance = "dark"
                        }
                        AppMenuSeparator {}
                        // Choosing a theme of the other kind than the window
                        // shows makes the window that kind.
                        AppMenu {
                            id: lightThemeMenu

                            objectName: "lightThemeMenu"
                            title: qsTr("Light theme")

                            Instantiator {
                                model: Themes.lightThemes

                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    chosen: Themes.lightTheme === modelData.id
                                    onTriggered: Themes.choose(modelData.id)
                                }
                                onObjectAdded: (index, object) => lightThemeMenu.insertItem(index,
                                                                                            object)
                                onObjectRemoved: (index, object) => lightThemeMenu.removeItem(object)
                            }
                        }
                        AppMenu {
                            id: darkThemeMenu

                            objectName: "darkThemeMenu"
                            title: qsTr("Dark theme")

                            Instantiator {
                                model: Themes.darkThemes

                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    chosen: Themes.darkTheme === modelData.id
                                    onTriggered: Themes.choose(modelData.id)
                                }
                                onObjectAdded: (index, object) => darkThemeMenu.insertItem(index,
                                                                                           object)
                                onObjectRemoved: (index, object) => darkThemeMenu.removeItem(object)
                            }
                        }
                        AppMenuSeparator {}
                        // The page of the score in every theme of a kind:
                        // each theme's own, or one chosen (ADR-0289).
                        AppMenu {
                            id: lightThemePageMenu

                            objectName: "lightThemePageMenu"
                            title: qsTr("Page in light themes")

                            AppMenuItem {
                                text: qsTr("As the theme")
                                chosen: Themes.lightThemePage.length === 0
                                onTriggered: Themes.lightThemePage = ""
                            }
                            AppMenuSeparator {}
                            Instantiator {
                                model: Themes.pages

                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    chosen: Themes.lightThemePage === modelData.id
                                    onTriggered: Themes.lightThemePage = modelData.id
                                }
                                // After "As the theme" and its separator.
                                onObjectAdded: (index, object) => lightThemePageMenu.insertItem(
                                                   index + 2, object)
                                onObjectRemoved: (index, object) => lightThemePageMenu.removeItem(
                                                     object)
                            }
                        }
                        AppMenu {
                            id: darkThemePageMenu

                            objectName: "darkThemePageMenu"
                            title: qsTr("Page in dark themes")

                            AppMenuItem {
                                text: qsTr("As the theme")
                                chosen: Themes.darkThemePage.length === 0
                                onTriggered: Themes.darkThemePage = ""
                            }
                            AppMenuSeparator {}
                            Instantiator {
                                model: Themes.pages

                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    chosen: Themes.darkThemePage === modelData.id
                                    onTriggered: Themes.darkThemePage = modelData.id
                                }
                                // After "As the theme" and its separator.
                                onObjectAdded: (index, object) => darkThemePageMenu.insertItem(
                                                   index + 2, object)
                                onObjectRemoved: (index, object) => darkThemePageMenu.removeItem(
                                                     object)
                            }
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "view.zoomIn"
                        text: qsTr("Zoom in")
                        enabled: window.hasScore && scoreView.zoom < scoreView.maxZoom
                        onTriggered: scoreView.zoomIn()
                    }
                    AppMenuItem {
                        command: "view.zoomOut"
                        text: qsTr("Zoom out")
                        enabled: window.hasScore && scoreView.zoom > scoreView.minZoom
                        onTriggered: scoreView.zoomOut()
                    }
                    AppMenuItem {
                        command: "view.fitWidth"
                        text: qsTr("Fit the page width")
                        enabled: window.hasScore
                        onTriggered: scoreView.fitWidth()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "view.noteEffects"
                        text: qsTr("Note effects")
                        enabled: window.hasScore
                        chosen: window.hasScore && palette.opened
                        onTriggered: palette.opened = !palette.opened
                    }
                    AppMenuItem {
                        command: "view.songAndTracks"
                        text: qsTr("Song and track")
                        enabled: window.hasScore
                        chosen: window.hasScore && window.showSongPane
                        onTriggered: window.showSongPane = !window.showSongPane
                    }
                    AppMenuItem {
                        command: "view.tuner"
                        text: qsTr("Tuner")
                        chosen: window.showTuner
                        onTriggered: window.toggleTuner()
                    }
                    AppMenuItem {
                        objectName: "allTracksMenuItem"
                        command: "view.allTracks"
                        text: qsTr("All tracks")
                        enabled: window.hasScore && score.trackNames.length > 1
                        chosen: window.hasScore && score.multiTrack
                        onTriggered: score.multiTrack = !score.multiTrack
                    }
                    AppMenuItem {
                        objectName: "allVoicesItem"
                        command: "view.allVoices"
                        text: qsTr("Show all voices")
                        chosen: !windowState.dimInactiveVoices
                        onTriggered: windowState.dimInactiveVoices = !windowState.dimInactiveVoices
                    }
                    AppMenuItem {
                        objectName: "tracksTabMenuItem"
                        command: "view.tracks"
                        text: qsTr("Tracks")
                        enabled: window.hasScore
                        chosen: lowerPanelState.shown && lowerPanelState.tab === "tracks"
                        onTriggered: lowerPanelState.toggleTab("tracks")
                    }
                    AppMenuItem {
                        command: "view.pianoRoll"
                        text: qsTr("Piano roll")
                        enabled: window.hasScore
                        chosen: lowerPanelState.shown && lowerPanelState.tab === "piano-roll"
                        onTriggered: lowerPanelState.toggleTab("piano-roll")
                    }
                    AppMenuItem {
                        objectName: "effectsTabMenuItem"
                        command: "view.effects"
                        text: qsTr("Effects")
                        enabled: window.hasScore
                        chosen: lowerPanelState.shown && lowerPanelState.tab === "effects"
                        onTriggered: lowerPanelState.toggleTab("effects")
                    }
                    AppMenuItem {
                        objectName: "lowerPanelFullWidthMenuItem"
                        command: "view.lowerPanelFullWidth"
                        text: qsTr("Lower panel across the whole window")
                        enabled: window.hasScore
                        chosen: lowerPanelState.fullWidth
                        onTriggered: lowerPanelState.fullWidth = !lowerPanelState.fullWidth
                    }
                    // The lower panel's view and lanes (ADR-0265).
                    AppMenu {
                        id: lowerPanelMenu

                        objectName: "lowerPanelMenu"
                        title: qsTr("Piano roll lanes")

                        AppMenuItem {
                            command: "panel.zoomIn"
                            text: qsTr("Zoom in")
                            enabled: lowerPanelState.shown && window.lowerPanel().axis.canZoomIn
                            onTriggered: window.lowerPanel().axis.zoomIn()
                        }
                        AppMenuItem {
                            command: "panel.zoomOut"
                            text: qsTr("Zoom out")
                            enabled: lowerPanelState.shown && window.lowerPanel().axis.canZoomOut
                            onTriggered: window.lowerPanel().axis.zoomOut()
                        }
                        AppMenuItem {
                            command: "panel.wholeSong"
                            text: qsTr("The whole song")
                            enabled: lowerPanelState.shown
                            onTriggered: window.lowerPanel().axis.showWholeSong()
                        }
                        AppMenuSeparator {}
                        Instantiator {
                            model: lowerLanes

                            delegate: AppMenuItem {
                                required property string lane
                                required property string name
                                required property string commandSuffix
                                required property bool shown
                                required property bool hasPoints

                                command: commandSuffix.length > 0 ? ("panel.lane" + commandSuffix) : ""
                                text: name
                                enabled: window.hasScore
                                chosen: shown
                                marked: !shown && hasPoints
                                onTriggered: window.toggleLane(lane)
                            }
                            onObjectAdded: (index, object) => lowerPanelMenu.insertItem(index + 4,
                                                                                        object)
                            onObjectRemoved: (index, object) => lowerPanelMenu.removeItem(object)
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "nextSongItem"
                        command: "view.nextSong"
                        text: qsTr("Next song")
                        enabled: documents.count > 1
                        onTriggered: window.nextSong()
                    }
                    AppMenuItem {
                        objectName: "previousSongItem"
                        command: "view.previousSong"
                        text: qsTr("Previous song")
                        enabled: documents.count > 1
                        onTriggered: window.previousSong()
                    }
                }

                // The layout adjustments at the caret (ADR-0152), each one undo
                // step.
                AppMenu {
                    objectName: "layoutMenu"
                    title: qsTr("&Layout")

                    AppMenuItem {
                        objectName: "moreRoomItem"
                        command: "layout.moreRoom"
                        text: qsTr("More room before the beat")
                        enabled: window.atCaret
                        onTriggered: score.changeRoom(1)
                    }
                    AppMenuItem {
                        objectName: "lessRoomItem"
                        command: "layout.lessRoom"
                        text: qsTr("Less room before the beat")
                        enabled: window.atCaret
                        onTriggered: score.changeRoom(-1)
                    }
                    AppMenuItem {
                        objectName: "noRoomItem"
                        command: "layout.noRoom"
                        text: qsTr("Reset room before the beat")
                        enabled: window.atCaret && score.caretRoom !== 0
                        onTriggered: score.removeRoom()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "looserItem"
                        command: "layout.looser"
                        text: qsTr("Looser measure")
                        enabled: window.atCaret
                        onTriggered: score.changeMeasureSpacing(10)
                    }
                    AppMenuItem {
                        objectName: "tighterItem"
                        command: "layout.tighter"
                        text: qsTr("Tighter measure")
                        enabled: window.atCaret
                        onTriggered: score.changeMeasureSpacing(-10)
                    }
                    AppMenuItem {
                        objectName: "spacedAsOthersItem"
                        command: "layout.spacedAsOthers"
                        text: qsTr("Reset measure spacing")
                        enabled: window.atCaret
                        onTriggered: score.resetMeasureSpacing()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "systemBreakItem"
                        command: "layout.systemBreak"
                        text: qsTr("Start a system here")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.System
                        onTriggered: window.toggleBreak(ScoreDocument.System)
                    }
                    AppMenuItem {
                        objectName: "pageBreakItem"
                        command: "layout.pageBreak"
                        text: qsTr("Start a page here")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.Page
                        onTriggered: window.toggleBreak(ScoreDocument.Page)
                    }
                    AppMenuItem {
                        objectName: "keepItem"
                        command: "layout.keepWithBefore"
                        text: qsTr("Keep with the measure before")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.Keep
                        onTriggered: window.toggleBreak(ScoreDocument.Keep)
                    }
                    AppMenuItem {
                        objectName: "autoBreakItem"
                        command: "layout.breakAsItFalls"
                        text: qsTr("Break as it falls")
                        enabled: window.atCaret && score.caretMeasure > 0
                        chosen: enabled && score.caretBreak === ScoreDocument.Auto
                        onTriggered: score.setCaretBreak(ScoreDocument.Auto)
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "lockBreaksItem"
                        command: "layout.lockBreaks"
                        text: score.hasSelection ? qsTr("Lock the system breaks of the selection")
                                                 : qsTr("Lock the system breaks")
                        enabled: window.atCaret && !score.busy
                        onTriggered: score.lockBreaks()
                    }
                    AppMenuItem {
                        objectName: "unlockBreaksItem"
                        command: "layout.unlockBreaks"
                        text: score.hasSelection ? qsTr("Unlock the system breaks of the selection")
                                                 : qsTr("Unlock the system breaks")
                        enabled: window.atCaret
                        onTriggered: score.unlockBreaks()
                    }
                    AppMenuItem {
                        objectName: "clearLayoutItem"
                        command: "layout.clearAdjustments"
                        text: qsTr("Clear layout adjustments…")
                        enabled: window.atCaret
                        onTriggered: window.made(clearLayoutDialogLoader).open()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "layoutMarksItem"
                        command: "layout.showAdjustments"
                        text: qsTr("Show layout adjustments")
                        chosen: window.layoutMarks
                        onTriggered: window.layoutMarks = !window.layoutMarks
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "layout.settings"
                        text: qsTr("Layout settings…")
                        enabled: window.hasScore
                        onTriggered: window.made(layoutSettingsDialogLoader).open()
                    }
                }

                AppMenu {
                    objectName: "soundMenu"
                    title: qsTr("&Sound")

                    AppMenuItem {
                        command: "sound.play"
                        text: audio.playingSong ? qsTr("Pause") : qsTr("Play")
                        enabled: window.hasScore
                        onTriggered: audio.togglePlayback()
                    }
                    AppMenuItem {
                        command: "sound.stop"
                        text: qsTr("Back to the start")
                        enabled: window.hasScore && (audio.playingSong || audio.position > 0)
                        onTriggered: audio.stopPlayback()
                    }
                    AppMenuItem {
                        command: "sound.loop"
                        text: audio.looping ? qsTr("End the A-B loop")
                                            : audio.loopMarked ? qsTr("Mark B of the loop")
                                                               : qsTr("Mark A of the loop")
                        enabled: window.hasScore
                        onTriggered: audio.markLoop()
                    }
                    // The song's named loops (ADR-0197): choosing one loops
                    // its measures at once.
                    AppMenu {
                        id: loopsMenu

                        objectName: "loopsMenu"
                        title: qsTr("Saved loops")
                        enabled: window.hasScore

                        Instantiator {
                            model: score.loops

                            delegate: AppMenuItem {
                                required property var modelData

                                text: qsTr("%1 (measures %2 to %3)").arg(modelData.name)
                                      .arg(modelData.first + 1).arg(modelData.last + 1)
                                onTriggered: window.playLoop(modelData.name, modelData.first,
                                                             modelData.last)
                            }
                            onObjectAdded: (index, object) => loopsMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => loopsMenu.removeItem(object)
                        }
                        AppMenuSeparator {
                            visible: score.loops.length > 0
                            height: visible ? implicitHeight : 0
                        }
                        AppMenuItem {
                            objectName: "saveLoopItem"
                            text: audio.looping ? qsTr("Save the A-B loop…")
                                                : qsTr("Save the selected measures as a loop…")
                            enabled: audio.looping || score.hasSelection
                            onTriggered: window.askLoopName()
                        }
                        AppMenu {
                            id: removeLoopMenu

                            title: qsTr("Remove a saved loop")
                            enabled: score.loops.length > 0

                            Instantiator {
                                model: score.loops

                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    onTriggered: score.removeLoop(modelData.name)
                                }
                                onObjectAdded: (index, object) => removeLoopMenu.insertItem(index,
                                                                                            object)
                                onObjectRemoved: (index, object) => removeLoopMenu.removeItem(object)
                            }
                        }
                    }
                    AppMenuItem {
                        command: "sound.follow"
                        text: qsTr("Follow playback")
                        enabled: window.hasScore
                        chosen: scoreView.followCursor
                        onTriggered: scoreView.followCursor = !scoreView.followCursor
                    }
                    AppMenuItem {
                        command: "sound.metronome"
                        text: qsTr("Metronome")
                        chosen: score.metronome
                        onTriggered: score.metronome = !score.metronome
                    }
                    AppMenuItem {
                        command: "sound.countIn"
                        text: qsTr("Count-in")
                        chosen: audio.countIn
                        onTriggered: audio.countIn = !audio.countIn
                    }
                    AppMenuItem {
                        objectName: "pedalItem"
                        command: "sound.pedal"
                        text: footPedal.listening ? qsTr("MIDI pedal: %1").arg(footPedal.inputName)
                                              : qsTr("MIDI pedal…")
                        onTriggered: window.made(pedalDialogLoader).open()
                    }
                    AppMenuItem {
                        objectName: "trainerItem"
                        command: "sound.trainer"
                        text: qsTr("Speed trainer")
                        enabled: window.hasScore
                        chosen: audio.trainer
                        onTriggered: audio.trainer = !audio.trainer
                    }
                    AppMenuItem {
                        objectName: "slowerItem"
                        command: "sound.slower"
                        text: qsTr("Slower by 1 %")
                        enabled: score.speed > 25
                        onTriggered: score.speed = score.speed - 1
                    }
                    AppMenuItem {
                        objectName: "fasterItem"
                        command: "sound.faster"
                        text: qsTr("Faster by 1 %")
                        enabled: score.speed < 200
                        onTriggered: score.speed = score.speed + 1
                    }
                    AppMenuSeparator {}
                    // The General MIDI program of the track shown (ADR-0206),
                    // and the one it plays from the caret on (ADR-0208).
                    ProgramMenu {
                        objectName: "trackSoundMenu"
                        document: score
                        track: score.track
                    }
                    ProgramMenu {
                        objectName: "caretSoundMenu"
                        document: score
                        atCaret: true
                        enabled: score.caretPage >= 0 && program >= 0
                    }
                    AppMenuItem {
                        objectName: "removeSoundChangeItem"
                        command: "sound.removeChange"
                        text: qsTr("Remove the sound change here")
                        enabled: score.caretPage >= 0 && (score.caretMix.program?.here ?? false)
                        onTriggered: score.removeCaretSound()
                    }
                    // The chain of effects the Effects tab shows (ADR-0413):
                    // its commands act on the card chosen last.
                    AppMenu {
                        id: effectsMenu

                        objectName: "effectsMenu"
                        title: qsTr("Effects")
                        enabled: window.hasScore

                        AppMenu {
                            id: addEffectMenu

                            objectName: "addEffectMenu"
                            title: qsTr("Add effect")
                            enabled: effectChain.ready && !effectChain.full

                            Instantiator {
                                model: effectChain.kinds

                                delegate: AppMenuItem {
                                    required property var modelData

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
                        }
                        AppMenuItem {
                            objectName: "bypassEffectItem"
                            command: "effects.bypass"
                            text: effectChain.current < 0
                                  ? qsTr("Turn the effect off")
                                  : effectChain.currentBypassed
                                    ? qsTr("Turn %1 on").arg(effectChain.currentName)
                                    : qsTr("Turn %1 off").arg(effectChain.currentName)
                            enabled: effectChain.current >= 0
                            onTriggered: effectChain.setBypassed(effectChain.current,
                                                                 !effectChain.currentBypassed)
                        }
                        AppMenuItem {
                            command: "effects.moveEarlier"
                            text: qsTr("Move the effect earlier")
                            enabled: effectChain.current > 0
                            onTriggered: effectChain.move(effectChain.current,
                                                          effectChain.current - 1)
                        }
                        AppMenuItem {
                            command: "effects.moveLater"
                            text: qsTr("Move the effect later")
                            enabled: effectChain.current >= 0
                                     && effectChain.current < effectChain.count - 1
                            onTriggered: effectChain.move(effectChain.current,
                                                          effectChain.current + 1)
                        }
                        AppMenuItem {
                            command: "effects.remove"
                            text: effectChain.current < 0
                                  ? qsTr("Remove the effect")
                                  : qsTr("Remove %1").arg(effectChain.currentName)
                            enabled: effectChain.current >= 0
                            onTriggered: effectChain.remove(effectChain.current)
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "effects.trackChain"
                            text: qsTr("The track's effects")
                            chosen: effectChain.chain === "track"
                            onTriggered: {
                                effectChain.chain = "track";
                                effectChain.show();
                            }
                        }
                        AppMenuItem {
                            command: "effects.reverbChain"
                            text: qsTr("The reverb bus's effects")
                            chosen: effectChain.chain === "reverb"
                            onTriggered: {
                                effectChain.chain = "reverb";
                                effectChain.show();
                            }
                        }
                        AppMenuItem {
                            command: "effects.delayChain"
                            text: qsTr("The delay bus's effects")
                            chosen: effectChain.chain === "delay"
                            onTriggered: {
                                effectChain.chain = "delay";
                                effectChain.show();
                            }
                        }
                        AppMenuItem {
                            command: "effects.masterChain"
                            text: qsTr("The master's effects")
                            chosen: effectChain.chain === "master"
                            onTriggered: {
                                effectChain.chain = "master";
                                effectChain.show();
                            }
                        }
                    }
                    AppMenu {
                        objectName: "soundbankMenu"
                        title: qsTr("Soundbank")

                        AppMenuItem {
                            command: "sound.soundFont"
                            text: audio.loadingSoundFont ? qsTr("Opening the SoundFont…")
                                                         : audio.soundFontName.length > 0
                                                           ? qsTr("SoundFont: %1").arg(audio.soundFontName)
                                                           : qsTr("Choose a SoundFont…")
                            enabled: !audio.loadingSoundFont
                            onTriggered: soundFontDialog.open()
                        }
                        AppMenuItem {
                            command: "sound.includedSoundFont"
                            // The SoundFont that comes with Ghostnote (ADR-0069), back
                            // after another sound was chosen.
                            shown: audio.includedSoundFont.length > 0
                            text: qsTr("Use the included SoundFont")
                            enabled: audio.soundFont !== audio.includedSoundFont
                                     && !audio.loadingSoundFont
                            onTriggered: audio.setSoundFont(audio.includedSoundFont)
                        }
                        AppMenuItem {
                            command: "sound.guitarSfz"
                            text: audio.guitarSfzName.length > 0
                                  ? qsTr("Guitars: %1").arg(audio.guitarSfzName)
                                  : qsTr("Choose an SFZ instrument for the guitars…")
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
                            enabled: audio.guitarSfz !== audio.includedGuitarSfz
                                     && !audio.loadingSoundFont
                            onTriggered: audio.setSfz("guitars", audio.includedGuitarSfz)
                        }
                        AppMenuItem {
                            command: "sound.bassSfz"
                            text: audio.bassSfzName.length > 0
                                  ? qsTr("Basses: %1").arg(audio.bassSfzName)
                                  : qsTr("Choose an SFZ instrument for the basses…")
                            enabled: !audio.loadingSoundFont
                            onTriggered: {
                                sfzDialog.tracks = "basses";
                                sfzDialog.open();
                            }
                        }
                        AppMenuItem {
                            command: "sound.builtinSynth"
                            text: qsTr("Use the built-in synthesizer")
                            enabled: (audio.soundFont.length > 0 || audio.guitarSfz.length > 0
                                      || audio.bassSfz.length > 0) && !audio.loadingSoundFont
                            onTriggered: audio.useBuiltinSound()
                        }
                    }
                    AppMenuSeparator {}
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
                            text: qsTr("System default")
                            chosen: audio.outputDeviceName.length === 0
                            onTriggered: audio.setOutputDevice("", "")
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            shown: audio.outputDevices.length === 0
                            enabled: false
                            text: audio.listingOutputDevices ? qsTr("Looking for devices…")
                                                             : qsTr("No output device found")
                        }
                        Instantiator {
                            model: audio.outputDevices

                            delegate: AppMenuItem {
                                required property var modelData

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
                        enabled: !audio.playing
                        onTriggered: audio.playTestTone(440, 1.5)
                    }
                }

                AppMenu {
                    objectName: "helpMenu"
                    title: qsTr("&Help")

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
                    AppMenuSeparator {}
                    AppMenuItem {
                        objectName: "checkForUpdates"
                        command: "help.checkUpdates"
                        text: qsTr("Check for updates…")
                        onTriggered: window.checkForUpdates()
                    }
                    AppMenuItem {
                        objectName: "checkUpdatesAtStart"
                        command: "help.checkUpdatesAtStart"
                        text: qsTr("Check for updates at start")
                        chosen: updates.checkAtStart
                        onTriggered: updates.checkAtStart = !updates.checkAtStart
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        command: "help.about"
                        text: qsTr("About Ghostnote")
                        onTriggered: window.made(aboutDialogLoader).open()
                    }
                }
            }
        }

        SongString {
            id: songString

            objectName: "songString"
            // Under the command bar for the Tab key, as a person reads it,
            // and drawn over the tool row (ADR-0235).
            z: 1
            width: parent.width
            // Its line is the last two pixels of the command bar.
            y: commandBar.height - height / 2 - 1
            // The song starts to the right of the mark, not under it.
            startClear: commandBar.markRight
            enabled: window.hasScore
            position: audio.position
            duration: score.duration
            loopMarked: audio.loopMarked
            looping: audio.looping
            loopFrom: audio.loopFrom
            loopTo: audio.loopTo
            sections: score.sectionMarks
            measureStarts: score.measureStarts
            caretSeconds: window.hasScore && score.measureStarts.length > 0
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

            /// What is left for the track picker once the tools and the view
            /// switch have their room.
            readonly property real spare: width - entryBar.implicitWidth - 44
                                          - (allTracksToggle.visible ? allTracksToggle.implicitWidth + 8 : 0)
                                          - (viewSwitch.visible ? viewSwitch.implicitWidth + 8 : 0)

            y: commandBar.height
            width: parent.width
            height: 40
            visible: window.hasScore
            color: Theme.bar

            EntryBar {
                id: entryBar

                objectName: "entryBar"
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: 2
                document: score
                editor: caretEditor
                notesByClick: window.notesByClick
                compactVoices: toolRow.width < 920
                dimInactiveVoices: windowState.dimInactiveVoices
                onDimInactiveVoicesToggled: windowState.dimInactiveVoices = !windowState.dimInactiveVoices
                onNotesByClickRequested: window.notesByClick = !window.notesByClick
                // Tools for the caret: there is none before a staff is shown.
                enabled: score.caretPage >= 0
                opacity: enabled ? 1.0 : 0.38
                onMeasureRequested: scoreView.openMeasurePopupAtCaret()
                onChordRequested: scoreView.openChordPopupAtCaret()
                onTextRequested: scoreView.openTextPopupAtCaret()
                onLyricsRequested: scoreView.openLyricsPopupAtCaret()
            }

            Row {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: 2
                spacing: 8

                IconButton {
                    id: allTracksToggle

                    objectName: "allTracksToggle"
                    visible: score.trackNames.length > 1
                    implicitWidth: Theme.toolSmall
                    implicitHeight: Theme.toolSmall
                    padding: 4
                    iconPath: Icons.allTracks
                    checked: score.multiTrack
                    onClicked: score.multiTrack = !score.multiTrack
                    tip: score.multiTrack
                         ? (score.visibleTrackCount < score.trackNames.length
                            ? qsTr("All tracks (%1 of %2 shown)").arg(score.visibleTrackCount).arg(score.trackNames.length)
                            : qsTr("All tracks"))
                         : qsTr("Show all tracks")

                    // Restrained indicator when multitrack is showing a filtered subset.
                    Rectangle {
                        width: 5
                        height: 5
                        radius: 2.5
                        anchors.top: parent.top
                        anchors.right: parent.right
                        anchors.topMargin: 3
                        anchors.rightMargin: 3
                        color: Theme.accent
                        visible: score.multiTrack && score.visibleTrackCount < score.trackNames.length
                    }
                }

                Picker {
                    id: trackPicker

                    objectName: "trackPicker"
                    width: Math.max(88, Math.min(200, toolRow.spare))
                    filled: true
                    visible: score.trackNames.length > 1
                    takesFocus: false
                    model: score.trackNames
                    // Each track in its hue and instrument icon, as in the song panel.
                    swatches: score.trackNames.map((name, index) => Theme.trackHue(index))
                    icons: score.tracks.map(track => Icons.instrument(track.icon ?? ""))
                    iconSolid: true
                    onActivated: index => score.focusTrack(index)
                    // Set after the model has been replaced: a new model resets
                    // the index, which would undo a binding.
                    onModelChanged: Qt.callLater(showTrack)
                    Accessible.name: qsTr("Track")

                    function showTrack() {
                        const active = score.multiTrack ? score.caretTrack : score.track;
                        if (active >= 0 && active < count)
                            currentIndex = active;
                    }

                    Connections {
                        target: score

                        function onTrackChanged() {
                            trackPicker.showTrack();
                        }
                        function onCaretChanged() {
                            if (score.multiTrack)
                                trackPicker.showTrack();
                        }
                    }
                    ToolTip.visible: hovered && !popup.visible
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: qsTr("Track")
                }

                SegmentedControl {
                    id: viewSwitch

                    objectName: "viewSwitch"
                    // In a narrow window the View menu has the same choices.
                    visible: toolRow.width >= entryBar.implicitWidth + implicitWidth + 44
                                              + (trackPicker.visible
                                                 ? 96 + (allTracksToggle.visible ? allTracksToggle.implicitWidth + 8 : 0)
                                                 : 0)
                    labels: [qsTr("Notation"), qsTr("Tablature"), qsTr("Both")]
                    enabledChoices: [true, score.hasTablature, score.hasTablature]
                    currentIndex: !score.hasTablature ? 0 : score.view === ScoreDocument.Standard ? 0
                                  : score.view === ScoreDocument.Tablature ? 1 : 2
                    onActivated: index => score.view = [ScoreDocument.Standard,
                                                        ScoreDocument.Tablature,
                                                        ScoreDocument.Both][index]
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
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
            onCloseRequested: index => documents.requestClose(index)
        }
    }

    Item {
        id: content

        anchors.fill: parent

        WelcomePane {
            anchors.fill: parent
            anchors.leftMargin: leftPanelRail.visible ? leftPanelRail.width : 0
            anchors.rightMargin: rightDock.width + rightPanelRail.width
            opacity: window.hasScore ? 0.0 : 1.0
            visible: opacity > 0
            recentScores: recent.scores
            onOpenRequested: window.openScore()
            onNewRequested: window.newSong()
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

        // The left edge strip: toggles panels that dock on the left.
        PanelRail {
            id: leftPanelRail

            objectName: "leftPanelRail"
            side: "left"
            z: 2
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? lowerPanelLoader.top : parent.bottom
            anchors.left: parent.left
            visible: window.hasScore

            IconButton {
                objectName: "effectsRailButton"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 4
                iconPath: Icons.panelLeft
                tip: qsTr("Note effects")
                keys: KeyMap.labels["view.noteEffects"] ?? ""
                checked: palette.opened
                onClicked: palette.opened = !palette.opened
            }
        }

        // The note effects (ADR-0109): slides in from the left; the score
        // makes room for it.
        EffectsPalette {
            id: palette

            objectName: "effectsPanel"
            // Before the score for the Tab key, as a person reads them, and
            // drawn over it as it slides (ADR-0235).
            z: 1

            readonly property bool shown: opened && window.hasScore

            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? lowerPanelLoader.top : parent.bottom
            anchors.left: leftPanelRail.right
            width: shown ? fullWidth : 0
            visible: width > 0
            document: score
            editor: caretEditor
            onOpenedChanged: {
                if (opened)
                    window.keepOneSide(false);
            }

            Behavior on width {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }
        }

        ScoreView {
            id: scoreView

            objectName: "scoreView"
            layoutMarks: window.layoutMarks
            anchors.top: parent.top
            anchors.bottom: lowerPanelLoader.top
            anchors.left: palette.right
            anchors.right: rightDock.left
            document: score
            editor: caretEditor
            notesByClick: window.notesByClick
            dimInactiveVoices: windowState.dimInactiveVoices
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
            opacity: window.hasScore ? 1.0 : 0.0
            visible: opacity > 0

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }
        }

        // Under the score, between the palette and the right dock (ADR-0265):
        // made the first time it shows (START-1), then kept. It takes the
        // height the player gave it, leaving the score Theme.scoreRoom.
        Loader {
            id: lowerPanelLoader

            objectName: "lowerPanelLoader"
            anchors.bottom: parent.bottom
            anchors.left: lowerPanelState.full ? parent.left : palette.right
            anchors.right: lowerPanelState.full ? parent.right : rightDock.left
            height: lowerPanelState.shown ? Math.min(lowerPanelState.height,
                                                     content.height - Theme.scoreRoom) : 0
            visible: lowerPanelState.shown
            active: false
            sourceComponent: LowerPanel {
                objectName: "lowerPanel"
                document: score
                lanes: lowerLanes
                effects: effectChain
                meters: meterHub
                recordingController: recording
                activeTab: lowerPanelState.tab
                dimInactiveVoices: windowState.dimInactiveVoices
                cursorSeconds: audio.playingSong || audio.position > 0 ? audio.position : -1
                cursorSpeed: audio.positionSpeed
                playing: audio.playingSong
                onTabRequested: tab => lowerPanelState.tab = tab
                onTuningRequested: track => {
                    window.showSongPane = true;
                    const pane = window.songPane();
                    if (pane)
                        pane.openTuning(track);
                }
                onSeekRequested: seconds => audio.seek(seconds)
                onCloseRequested: lowerPanelState.open = false
                fullWidth: lowerPanelState.fullWidth
                onFullWidthToggled: lowerPanelState.fullWidth = !lowerPanelState.fullWidth
                onHeightChosen: height => lowerPanelState.height = Math.max(smallest, Math.min(
                    height, content.height - Theme.scoreRoom))
            }
        }
        Connections {
            target: lowerPanelState

            function onOpenChanged() {
                if (lowerPanelState.open && lowerPanelState.shown) {
                    const panel = window.lowerPanel();
                    if (panel)
                        panel.focusCaret();
                }
            }
            function onShownChanged() {
                if (lowerPanelState.shown)
                    window.made(lowerPanelLoader);
            }
        }

        // The right of the score: the song panel or the tuner, one at a
        // time. It slides in and the score makes room for it; it is as wide
        // as the panel it shows.
        Item {
            id: rightDock

            objectName: "rightDock"
            /// The panel it shows: "song", "tuner" or none.
            readonly property string panel: window.showTuner ? "tuner"
                                            : window.showSongPane && window.hasScore ? "song" : ""
            /// The one it showed last, which stays in it while it closes.
            property string held

            /// The song panel is this wide once in.
            readonly property real fullWidth: 320
            /// The tuner, read from a metre, is wider in a wide window
            /// (ADR-0290): 320 up to a window 1280 wide, 440 from 1600, and
            /// in proportion between.
            readonly property real tunerWidth: Math.round(Math.max(fullWidth, Math.min(440,
                fullWidth + (window.width - 1280) * (440 - fullWidth) / (1600 - 1280))))
            /// How far it has slid in, from 0 to 1. Only opening and closing
            /// slide: a change of the window's width changes the tuner's at
            /// once, so that it follows the window's edge.
            property real slid: panel.length > 0 ? 1 : 0

            onPanelChanged: {
                if (panel.length > 0)
                    held = panel;
            }
            onHeldChanged: {
                if (held === "song")
                    window.made(songPaneLoader);
            }
            Component.onCompleted: held = panel

            z: 1
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? lowerPanelLoader.top : parent.bottom
            anchors.right: rightPanelRail.left
            width: Math.round(slid * (held === "tuner" ? tunerWidth : fullWidth))
            visible: width > 0
            clip: true

            Behavior on slid {
                NumberAnimation {
                    duration: Theme.calm
                    easing.type: Easing.OutCubic
                }
            }

            // Made the first time it shows, then kept: the welcome pane
            // never shows it (START-1, ADR-0247).
            Loader {
                id: songPaneLoader

                objectName: "songPaneLoader"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                active: false
                visible: rightDock.held === "song"
                sourceComponent: SongPane {
                    objectName: "songPane"
                    width: fullWidth
                    document: score
                    onCloseRequested: window.showSongPane = false
                    onEffectsRequested: effectChain.show()
                    onMixLaneRequested: (track, parameter, measure) => {
                        score.setCaretTrack(track);
                        lowerLanes.show(parameter, true);
                        lowerPanelState.tab = "piano-roll";
                        lowerPanelState.open = true;
                        if (measure >= 0 && lowerPanelState.shown) {
                            const panel = window.lowerPanel();
                            if (panel)
                                Qt.callLater(() => panel.axis.showMeasure(measure));
                        }
                    }
                }
            }

            TunerPane {
                id: tunerPane

                objectName: "tunerPane"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: rightDock.tunerWidth
                visible: rightDock.held === "tuner"
                opened: window.showTuner
                remember: window.rememberSettings
                document: score
                onCloseRequested: window.showTuner = false
            }
        }

        // The right edge strip: panels that dock at the right edge at the top,
        // and lower panel views at the bottom.
        PanelRail {
            id: rightPanelRail

            objectName: "rightPanelRail"
            side: "right"
            z: 2
            anchors.top: parent.top
            anchors.bottom: lowerPanelState.full ? lowerPanelLoader.top : parent.bottom
            anchors.right: parent.right

            IconButton {
                objectName: "songPaneRailButton"
                visible: window.hasScore
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 4
                iconPath: Icons.panelRight
                tip: qsTr("Song and track")
                keys: KeyMap.labels["view.songAndTracks"] ?? ""
                checked: window.showSongPane
                onClicked: window.showSongPane = !window.showSongPane
            }
            IconButton {
                objectName: "tunerRailButton"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 4
                iconPath: Icons.tuner
                tip: qsTr("Tuner")
                keys: KeyMap.labels["view.tuner"] ?? ""
                checked: window.showTuner
                onClicked: window.toggleTuner()
            }

            bottomTools: IconButton {
                objectName: "pianoRollRailButton"
                visible: window.hasScore
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 4
                iconPath: Icons.panelBottom
                tip: lowerPanelState.tab === "tracks" ? qsTr("Tracks") : qsTr("Piano roll")
                keys: KeyMap.labels["view.pianoRoll"] ?? ""
                checked: lowerPanelState.shown
                onClicked: lowerPanelState.toggle()
            }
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
            property var details: []
            /// What the button of a notice that offers one does, and its name.
            property var action: null
            property string actionText

            /// An error, in the danger colours.
            function show(text: string) {
                message = text;
                error = true;
                details = [];
                action = null;
                shown = true;
                hideTimer.restart();
            }

            /// Something done, with `lines` to read on demand.
            function inform(text: string, lines: var) {
                message = text;
                error = false;
                details = lines;
                action = null;
                shown = true;
                hideTimer.restart();
            }

            /// News, with a button named `button` that calls `act`.
            function offer(text: string, button: string, act: var) {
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
            x: Math.round(scoreView.x + (scoreView.width - width) / 2)
            y: shown ? parent.height - height - 20 : parent.height + 8
            width: Math.min(Math.max(240, scoreView.width - 32), toastRow.implicitWidth + 36)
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
                onTriggered: toast.shown = false
            }

            // A sheet at the caret would cover a notice: it goes. An error stays.
            Connections {
                target: scoreView

                function onSheetOpenChanged() {
                    if (scoreView.sheetOpen && !toast.error)
                        toast.shown = false;
                }
            }

            // A click puts it away sooner; it goes by itself, so the keyboard
            // needs no way to it (ADR-0235).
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

                    Layout.maximumWidth: Math.max(140, scoreView.width - 104)
                                         - (detailsButton.visible ? detailsButton.implicitWidth + 12 : 0)
                    text: toast.message
                    wrapMode: Text.Wrap
                    color: toast.error ? Theme.dangerInk : Theme.ink
                }
                TextButton {
                    id: detailsButton

                    objectName: "toastButton"
                    visible: toast.details.length > 0 || toast.action !== null
                    text: toast.action !== null ? toast.actionText : qsTr("Details")
                    onClicked: {
                        if (toast.action !== null) {
                            const act = toast.action;
                            toast.shown = false;
                            act();
                            return;
                        }
                        const dialog = window.made(detailsDialogLoader);
                        if (!dialog)
                            return;
                        dialog.title = toast.message;
                        dialog.lines = toast.details;
                        toast.shown = false;
                        dialog.open();
                    }
                }
            }
        }
    }

    footer: StatusBar {
        objectName: "statusBar"
        visible: window.hasScore
        document: score
        editor: caretEditor
        view: scoreView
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
        lowerPanelOpen: lowerPanelState.open
        onLowerPanelToggled: lowerPanelState.toggle()
    }

    // The keys of every command (ADR-0202): a Shortcut for each menu item
    // that names one, with the keys the key map gives it, running the item
    // while it can run. Held down, the Layout menu's keys repeat through the
    // layout lane, which lays out only the newest request (ADR-0110, ADR-0152).
    Instantiator {
        objectName: "commandKeys"
        model: window.commandItems

        delegate: Shortcut {
            required property AppMenuItem modelData

            sequences: KeyMap.sequences[modelData.command] ?? []
            enabled: modelData.enabled && modelData.shown
            onActivated: modelData.triggered()
        }
    }
}
