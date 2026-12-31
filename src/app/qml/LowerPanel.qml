// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel under the score (ADR-0265): a header with its tabs, the
// track, its tools and its own buttons (ADR-0488), a ruler of the measures and
// sections as the song plays, and lanes stacked under it over one grid of
// measures and beats. Its time is the song as played, at the written
// tempo. It has its own zoom and scroll, follows playback as the score does
// and never moves by itself otherwise.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    /// Which tab shows: "tracks", "piano-roll", "instrument", "rig" or
    /// "effects".
    property string activeTab
    /// The tabs it holds: those docked where it is (ADR-0421).
    property var tabs: ["tracks", "piano-roll", "instrument", "rig", "effects"]
    /// Under the score: it may span the window and takes its height from its
    /// top edge. Elsewhere its edge or its window sizes it.
    property bool atBottom: true
    /// Docked at an edge: it offers to show its tab in a window of its own,
    /// and each tab's menu.
    property bool docked: true
    property ScoreDocument document: null
    /// The chain of effects the Effects tab shows and edits (ADR-0413), which
    /// the window keeps for its menus.
    property EffectChainEditor effects: null
    /// The guitar rig the Rig tab shows and edits (ADR-0441).
    property RigEditor rig: null
    /// The window's meters, which the Effects tab reads (ADR-0413).
    property MeterHub meters: null
    /// The caret's track's name, as the Effects tab names its chain.
    readonly property string effectsTrackName: document?.trackNames[document.caretTrack] || qsTr("Track")
    /// The lanes and how they are shown, which the window keeps.
    property LowerLanes lanes: null
    /// Controller managing an attached external audio recording (ADR-0383).
    property RecordingController recordingController: null
    /// Where playback stands, in seconds of the sequence that plays; negative
    /// for nowhere.
    property real cursorSeconds: -1
    /// The speed of the sequence `cursorSeconds` counts in.
    property real cursorSpeed: 1
    property bool playing: false
    property bool dimInactiveVoices: true
    /// Whether a click on a gap of the piano roll writes a note.
    property bool mouseWriting: false
    property string masterPosition: "corner"
    /// 0 for the height shared out by the tracks.
    property int tracksRowHeight: 0
    /// Keeps the keyboard in the panel when what had it goes (ADR-0482): a
    /// lane that is hidden, a folded one that opens.
    readonly property Item keyboardRest: tabRepeater.made > 0 ? tabRepeater.itemAt(tabs.indexOf(activeTab)) : null
    /// The time the panel shows (ADR-0265): its view, its marks, its cursor
    /// and every move of them.
    readonly property TimeAxis axis: timeAxis

    signal seekRequested(real seconds)
    signal closeRequested
    /// The top edge was dragged: the height the player gives the panel.
    signal heightChosen(int height)
    signal revealPartRequested()
    signal masterPositionChosen(string position)
    /// The settings are asked for, open at option `option`.
    signal settingsRequested(string option)
    signal tracksRowHeightChosen(int height)
    signal tabRequested(string tab)
    /// The tracks list asks for a track's lane of `parameter` under the piano roll.
    signal mixLaneRequested(int track, string parameter)
    /// The tracks list asks for a track's effects.
    signal effectsRequested(int track)
    /// A tab's menu was asked for (right click, the panel's menu button): its
    /// height, where it docks, its window.
    signal tabMenuRequested(string tab, Item button)
    /// That menu shows.
    property bool menuShown: false
    /// A tab is dragged, the pointer at `scenePoint`, and dropped there.
    signal tabDragged(string tab, point scenePoint)
    signal tabDropped(string tab, point scenePoint)
    signal tuningRequested(int track)
    signal addTrackRequested
    /// `ofKit`: a key of the kit of a drum track, not the stroke of that number.
    signal noteAuditionRequested(int midi, bool ofKit)
    /// The keys of the sampled kit the drums play (AudioController.drumKeys).
    property var drumKeys: []
    /// Its groups of microphones (AudioController.drumMicrophones).
    property var drumMicrophones: []
    /// The fader of one moves.
    signal microphoneMoved(int controller, int level)
    /// A note pressed on the instrument is to sound as its track does.
    signal instrumentNoteRequested(int midi, int string, int fret, bool rings, bool soft)

    /// The passage that repeats, in seconds of the sequence that plays, and
    /// whether it does.
    property real loopFrom: 0
    property real loopTo: 0
    property bool looping: false

    /// A passage to repeat was marked on the ruler, in those seconds.
    signal loopRequested(real from, real to)

    /// How the open tab is marked: "folder", "pill" or "line" (ADR-0488).
    property string tabLook: "line"
    /// What folds the panel: "panel", "grip", "round" or "none" for no button.
    property string foldLook: "panel"
    /// Folded, under the score: only its tabs show.
    property bool folded: false
    readonly property bool folds: atBottom && docked
    signal foldRequested(bool folded)
    /// The tab being dragged, and where one dragged over the tabs would go.
    property string draggedTab
    property real dropBefore: -1

    /// The score is folded: the panel stands in its place, with a line of
    /// tablature over it where the track has strings (ADR-0487).
    property bool scoreFolded: false
    /// The guide to the piano roll is open over it.
    property bool tourOpen: false
    /// The lane under the notes that the pointer is over.
    property var pointedLane: null
    signal scoreFoldRequested(bool folded)

    readonly property bool scoreLine: folds && scoreFolded && !folded && instrumentEditor.caretFretted
    /// What stands over the header, and where what the tab shows begins.
    readonly property real topRoom: scoreLine ? Theme.scaled(100) : 0
    readonly property real paneTop: topRoom + head.height

    // The piano roll's columns (ADR-0487): the names and the keyboard, the
    // time, and a gutter for the scales and what lies out of sight.
    readonly property bool rollShown: activeTab === "piano-roll"
    // A sampled kit's names are long, and their ends tell them apart.
    readonly property real rollHead: rollState.isSlim("keys") || width < Theme.scaled(520)
                                     ? Theme.scaled(62)
                                     : Math.max(Theme.laneHeader, Math.min(width / 4, notesHeadItem?.namesWidth ?? 0))
    readonly property real rollGutter: Theme.scaled(32)
    /// Too low for its rows: only the song in little shows.
    readonly property bool rollMini: restHeight < Theme.scaled(250)
    readonly property real slimLane: Theme.scaled(22)
    readonly property bool fretAids: rollState.guitar && (notesLaneItem?.fretted ?? false)
    /// The room for the time, and how wide it is drawn. Every width paints all
    /// the time shows again, so while an edge moves it is drawn a little wider
    /// than its room and cut off there, and to its room once the edge rests
    /// (ADR-0489).
    readonly property real timeRoom: Math.max(1, width - rollHead - rollGutter)
    readonly property real timeWidth: timeHeld > 0 ? timeHeld : timeRoom
    property real timeHeld: 0
    onTimeRoomChanged: {
        if (edgeMoves.running && rollShown && timeRoom > timeHeld)
            timeHeld = timeRoom + 256;
        edgeMoves.restart();
    }
    Timer {
        id: edgeMoves

        objectName: "edgeMoves"
        interval: 120
        onTriggered: root.timeHeld = 0
    }
    /// The gutter over the time drawn wider than its room.
    component TimeCut: Rectangle {
        objectName: "timeCut"
        anchors.right: parent.right
        width: root.rollGutter
        height: parent.height
        visible: root.timeWidth > root.timeRoom
        color: Theme.bar
    }

    onTracksRowHeightChanged: {
        if (trackSettings.rowHeight !== tracksRowHeight)
            trackSettings.rowHeight = tracksRowHeight;
    }

    QtObject {
        id: trackSettings
        property bool timeline: true
        property int rowHeight: root.tracksRowHeight
        property bool volumes: true
        property int side: Theme.scaled(376)
        onRowHeightChanged: {
            if (rowHeight !== root.tracksRowHeight)
                root.tracksRowHeightChosen(rowHeight);
        }
    }
    /// The height it rests at: it is shorter while it slides, and what it
    /// shows does not change with that.
    property real restHeight: height
    /// What the tab shows is in it, or going as it folds.
    readonly property bool paned: !folded || height > Theme.panelRow + 1
    readonly property real paneRoom: Math.max(0, height - paneTop)
    /// The height of what the tab shows. Folded it keeps the one it had: with
    /// none its lists would let their rows go and make them all again to unfold.
    property real paneHeight: 0

    onPaneRoomChanged: {
        if (height > Theme.panelRow + 1)
            paneHeight = paneRoom;
    }
    /// The size of a pane out of sight. It follows an edge once that rests, so
    /// that each step of a drag lays out only what shows (ADR-0489).
    property size restedPane: Qt.size(0, 0)

    onWidthChanged: paneSized()
    onPaneHeightChanged: paneSized()
    function paneSized() {
        if (restedPane.width > 0 && restedPane.height > 0)
            paneRest.restart();
        else
            restedPane = Qt.size(width, paneHeight);
    }
    /// Before that, what hides keeps the size it had.
    function paneHides() {
        if (paneRest.running) {
            paneRest.stop();
            restedPane = Qt.size(width, paneHeight);
        }
    }
    Timer {
        id: paneRest

        interval: 200
        onTriggered: root.restedPane = Qt.size(root.width, root.paneHeight)
    }

    /// Folds the panel to its tabs, or unfolds it to the height it had.
    function toggleFold() {
        foldRequested(!folded);
    }
    /// A hand on the panel leaves it `wanted` high, from the `tall` it was:
    /// too low for anything to show, it folds, and keeps the height it had.
    function pull(wanted: real, tall: real) {
        if (wanted >= Theme.scaled(96)) {
            heightChosen(Math.round(wanted));
        } else if (!folded) {
            heightChosen(Math.round(tall));
            foldRequested(true);
        }
    }

    function tabName(tab: string): string {
        return tab !== "instrument" ? PanelNames.title(tab)
                                    : instrumentNames[instrumentKind] ?? instrumentNames.other;
    }
    readonly property var instrumentNames: ({
        "percussion": qsTr("Percussion"), "fretboard": qsTr("Fretboard"), "bars": qsTr("Bars"),
        "voice": qsTr("Range"), "trumpet": qsTr("Valves"), "keyboard": qsTr("Keyboard"),
        "other": qsTr("Fingering")
    })
    /// What a tab is for, as its tip says it.
    function tabAbout(tab: string): string {
        switch (tab) {
        case "tracks":
            return qsTr("Tracks: the mix and the shape of the song");
        case "piano-roll":
            return qsTr("Piano roll: the notes in time");
        case "rig":
            return qsTr("Rig: the amp and the pedals of the track");
        case "effects":
            return qsTr("Effects: the console and the chains of effects");
        }
        return qsTr("%1: where what sounds is played").arg(tabName(tab));
    }
    /// The tab beside the one at `index`, with the keyboard on it.
    function stepTab(index: int, delta: int) {
        const next = (index + delta + tabs.length) % tabs.length;
        tabRequested(tabs[next]);
        tabRepeater.itemAt(next)?.forceActiveFocus(Qt.TabFocusReason);
    }
    /// Where `tab` would go if dropped at `scenePoint`: before which one ("" for
    /// the end) and where that is; null when the point is not on the tabs' row.
    function tabDropAt(tab: string, scenePoint: point): var {
        const at = head.mapFromItem(null, scenePoint.x, scenePoint.y);
        if (!visible || !docked || at.x < 0 || at.x > head.width || at.y < -Theme.scaled(6) || at.y > Theme.panelRow)
            return null;
        let end = tabRow.leftPadding;
        for (let index = 0; index < tabs.length; ++index) {
            const each = tabRepeater.itemAt(index);
            if (!each || tabs[index] === tab)
                continue;
            if (at.x < each.x + each.width / 2)
                return { before: tabs[index], x: each.x };
            end = each.x + each.width;
        }
        return { before: "", x: end };
    }

    /// Shows track `n`: the score goes to it, and with it every panel. In the
    /// Effects tab, a bus or the master too, under zero.
    function showTrack(n: int) {
        if (trackChip.desk)
            trackChip.desk.chooseTrack(n);
        else if (document && n !== document.caretTrack) {
            document.focusTrack(n);
            revealPartRequested();
        }
    }
    function stepTrack(delta: int) {
        const count = document?.trackNames.length ?? 0;
        if (count > 0 && !(trackChip.desk && trackChip.channel < 0))
            showTrack((trackChip.channel + delta + count) % count);
        else if (count > 0)
            showTrack(delta > 0 ? 0 : count - 1);
    }

    property bool notesFolded: false
    property int notesGridDen: 0
    property NotesLaneView notesLaneItem: null
    property PitchHeaderView notesHeadItem: null
    property var recordingLaneItem: null
    /// The lane opened or touched last: the last to fold for want of room.
    property string lastLane

    /// The icon of the instrument's tab, which says what is under it.
    readonly property string instrumentKind: {
        if (instrumentEditor.caretOnDrums)
            return "percussion";
        const body = instrumentEditor.caretInstrument;
        if (["", "piano", "other"].includes(body)
                || (root.lanes?.instrumentOptions ?? "").split(";").includes(body + ".view=keyboard"))
            return "keyboard";
        return ["guitar", "bass", "folk", "fretless"].includes(body) ? "fretboard"
             : ["marimba", "xylophone", "vibraphone"].includes(body) ? "bars" : body;
    }
    readonly property InstrumentPane instrumentPane: instrumentPaneLoader.item as InstrumentPane

    function currentSongFolder(): string {
        if (!root.document || !root.document.source)
            return "";
        const src = root.document.source.toString();
        const slash = src.lastIndexOf("/");
        return slash > 0 ? src.slice(0, slash) : "";
    }

    function syncRecordingBinding() {
        if (root.recordingController)
            root.recordingController.bindLaneView(root.recordingLaneItem);
    }

    /// Shows the caret's measure, as the panel opens.
    function showCaret() {
        if (document)
            timeAxis.showMeasure(document.caretMeasure);
    }
    /// Centres horizontally on the caret's measure and vertically on its notes.
    function focusCaret() {
        showCaret();
        if (notesLaneItem)
            notesLaneItem.centreOnCaret();
    }
    function wheel(event) {
        if (event.modifiers & Qt.ControlModifier) {
            const steps = (event.angleDelta.y || event.angleDelta.x) / 120;
            timeAxis.zoomAround(Math.pow(1.25, steps), event.x - rollHead);
        } else {
            // A swipe up or down on a touchpad turns a little to a side as well.
            const turn = event.angleDelta;
            const delta = Math.abs(turn.x) > Math.abs(turn.y) ? turn.x : turn.y;
            timeAxis.scrollBy(-delta / 120 * timeAxis.span / 8);
        }
    }

    /// Makes the rows of the notes taller or shorter about the pointer.
    function zoomRows(event) {
        const steps = (event.angleDelta.y || event.angleDelta.x) / 120;
        notesLaneItem?.zoomRows(Math.pow(1.15, steps), event.y);
    }

    onVisibleChanged: {
        if (visible) {
            makeShown();
            showCaret();
        }
    }
    function paneLoader(tab: string): Loader {
        return tab === "tracks" ? tracksPaneLoader : tab === "piano-roll" ? rollPaneLoader
             : tab === "instrument" ? instrumentPaneLoader
             : tab === "effects" && effects ? effectsPaneLoader : null;
    }
    // The panes that take the longest to make: made when first shown and then
    // kept, so that going back is at once.
    // `ahead`, in steps between frames, as the pointer rests on the tab: a click
    // finds it made, or makes what is left.
    function makePane(tab: string, ahead: bool) {
        const loader = paneLoader(tab);
        if (!loader || (ahead && loader.active))
            return;
        loader.asynchronous = ahead;
        loader.active = true;
    }
    // What the tab shows now; folded it waits until it unfolds.
    function makeShown() {
        if (visible && paned)
            makePane(activeTab, false);
    }
    onPanedChanged: makeShown()
    Timer {
        id: resting

        property string tab

        interval: 80
        onTriggered: root.makePane(tab, true)
    }
    onEffectsChanged: makeShown()
    /// Before another song shows: the rows of the tracks out of sight would be
    /// made again for it, and they go until they are shown. Not after: a song
    /// that is still being read has no pages, which hides the panel too.
    function letHiddenGo() {
        if (!visible || !paned || activeTab !== "tracks")
            tracksPaneLoader.active = false;
    }
    // Docked elsewhere, a tab has its pane there: two consoles would each write
    // how they show the song over the other.
    onTabsChanged: {
        if (!tabs.includes("tracks"))
            tracksPaneLoader.active = false;
        if (!tabs.includes("effects"))
            effectsPaneLoader.active = false;
        if (!tabs.includes("piano-roll"))
            rollPaneLoader.active = false;
        if (!tabs.includes("instrument"))
            instrumentPaneLoader.active = false;
    }
    /// The loader of the pane of `tab` to make ahead, if it is docked here.
    function paneAhead(tab: string): Loader {
        return tabs.includes(tab) ? paneLoader(tab) : null;
    }
    /// More made ahead: the piano roll, the instrument, the tools of the other
    /// tabs and the next channels of the effects; false with none left.
    function makeMore(): bool {
        const pane = ["piano-roll", "instrument"].find(tab => paneAhead(tab)?.active === false);
        if (pane) {
            makePane(pane, true);
            return true;
        }
        const more = [trackTools, rollTools, instrumentTools].find(each => !each.active && tabs.includes(each.tab));
        if (more) {
            more.kept = true;
            return true;
        }
        return effectsPaneLoader.item?.makeMore() ?? false;
    }
    onActiveTabChanged: makeShown()
    onRecordingControllerChanged: syncRecordingBinding()
    onRecordingLaneItemChanged: syncRecordingBinding()
    Component.onCompleted: {
        if (paneHeight <= 0) // folded from the start
            paneHeight = Math.max(0, restHeight - paneTop);
        makeShown();
        focusCaret();
        syncRecordingBinding();
    }
    Component.onDestruction: {
        if (root.recordingController)
            root.recordingController.bindLaneView(null);
    }

    color: Theme.bar

    RollState {
        id: rollState

        lanes: root.lanes
    }

    /// Opens `lane` when it is `folded`, by hand or for want of room, and folds
    /// it otherwise. Touching it lays the lanes out again, so whether it was
    /// folded is asked before.
    function turnLane(lane, folded) {
        root.lastLane = lane;
        rollState.fold(lane, !folded);
    }

    // A lane asked for opens, whatever it was before.
    Connections {
        function onLaneOpened(lane) {
            root.turnLane(lane, true);
        }

        target: root.lanes
    }

    CaretEditor {
        id: instrumentEditor

        document: root.document
    }

    TimeAxis {
        id: timeAxis

        objectName: "lowerAxis"
        document: root.document
        width: root.timeWidth
        position: root.cursorSeconds
        positionSpeed: root.cursorSpeed
        following: root.playing && root.visible && (root.activeTab === "piano-roll" || root.scoreLine)
    }

    LaterMenu {
        id: caretIcons

        sourceComponent: TrackIconPicker {
            document: root.document
        }
    }
    readonly property string caretIcon: root.document?.tracks[root.document.caretTrack]?.icon ?? ""

    // A stable example phrase: neither changing the settings nor redrawing
    // this view consumes a humanize seed or touches the selection. Times are
    // in quarters (480 ticks). Grey is the original attack, accent the result.
    component TimingPreview: Rectangle {
        id: timing

        required property bool humanize
        required property real amount
        property int division: 16
        property real swing: 0
        readonly property real step: humanize ? 0.25 : 4 / division
        readonly property var starts: humanize ? [0, 0.25, 0.5, 0.75]
                                               : [0.105, 0.424, 0.845, 1.335, 1.915, 2.391, 2.826, 3.391]
        readonly property var pitches: [3, 1, 0, 2, 4, 3, 0, 2]
        readonly property var scatter: [17, -19, 10, -14]
        readonly property var accents: [12, -9, 6, -13]

        function divisionAt(i: int): real {
            return (i + (i % 2 && i < division ? swing / 3 : 0)) * step;
        }

        function result(i: int): real {
            const start = starts[i];
            if (humanize)
                return start + Math.round(amount * scatter[i]) / 480;
            const target = divisionAt(Math.round(start / step));
            return start + amount * (target - start);
        }

        implicitHeight: Theme.scaled(112)
        color: Theme.bar
        border.color: Theme.line
        radius: Theme.radiusSmall

        RowLayout {
            id: legend
            anchors.top: parent.top
            anchors.topMargin: 7
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            spacing: 5
            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("Example")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
            }
            Rectangle { width: 10; height: 4; radius: 2; color: Theme.faint }
            PlainLabel {
                text: qsTr("Original")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
            }
            Rectangle { Layout.leftMargin: 5; width: 10; height: 6; radius: 2; color: Theme.accent }
            PlainLabel {
                text: qsTr("Result")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
            }
        }
        Item {
            id: phrase
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: legend.bottom
            anchors.bottom: parent.bottom
            anchors.margins: 10
            readonly property real beatWidth: width / (timing.humanize ? 1 : 4)
            readonly property real laneHeight: height / (timing.humanize ? 4 : 5)

            Repeater {
                model: timing.humanize ? 5 : timing.division + 1
                Rectangle {
                    required property int index
                    x: Math.round(timing.divisionAt(index) * phrase.beatWidth)
                    height: phrase.height
                    width: 1
                    color: timing.humanize || index % (timing.division / 4) === 0 ? Theme.faint : Theme.line
                }
            }
            Repeater {
                model: timing.starts.length
                Item {
                    id: attack
                    required property int index
                    y: timing.pitches[index] * phrase.laneHeight
                    width: phrase.beatWidth * (timing.humanize ? 0.15 : 0.27)
                    height: phrase.laneHeight
                    Rectangle {
                        x: timing.starts[attack.index] * phrase.beatWidth
                        width: parent.width
                        height: 4
                        radius: 2
                        color: Theme.faint
                    }
                    Rectangle {
                        x: timing.result(attack.index) * phrase.beatWidth
                        y: 5
                        width: parent.width
                        height: Math.max(4, phrase.laneHeight - 7)
                        radius: 2
                        color: Theme.accent
                        opacity: timing.humanize ? 0.72 + timing.accents[attack.index] * timing.amount / 48 : 1
                    }
                }
            }
        }
    }

    component PercentControl: ColumnLayout {
        id: pctCtrl

        required property string title
        required property int percent
        property string sliderObjectName
        property string stepperObjectName

        signal edited(int nextPercent)

        Layout.fillWidth: true
        spacing: 4

        Label {
            text: pctCtrl.title
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Fader {
                id: slider

                objectName: pctCtrl.sliderObjectName
                Layout.fillWidth: true
                from: 0
                to: 100
                stepSize: 1
                tip: pctCtrl.title
                onMoved: pctCtrl.edited(Math.round(value))

                Binding {
                    target: slider
                    property: "value"
                    value: pctCtrl.percent
                    when: !slider.pressed
                    restoreMode: Binding.RestoreNone
                }
            }

            Stepper {
                id: stepper

                objectName: pctCtrl.stepperObjectName
                from: 0
                to: 100
                stepSize: 5
                Accessible.name: pctCtrl.title
                textFromValue: (value, locale) => qsTr("%1 %").arg(value)
                validator: RegularExpressionValidator {
                    regularExpression: /[0-9]{0,3}\s*%?/
                }
                onValueModified: pctCtrl.edited(value)

                Binding {
                    target: stepper
                    property: "value"
                    value: pctCtrl.percent
                    when: !stepper.activeFocus
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    // The score folded: a line of tablature, each number over its note.
    Rectangle {
        id: tabLine

        width: parent.width
        height: Theme.scaled(100)
        visible: root.scoreLine
        color: Theme.page
        clip: true

        Column {
            x: root.rollHead - width - Theme.scaled(14)
            anchors.verticalCenter: parent.verticalCenter

            Repeater {
                model: ["T", "A", "B"]

                delegate: PlainLabel {
                    required property string modelData

                    tells: false
                    text: modelData
                    font.pixelSize: Theme.scaled(18)
                    font.weight: Font.Bold
                    lineHeight: 0.8
                    color: Theme.pageInk
                }
            }
        }
        Loader {
            id: tabLoader

            x: root.rollHead
            width: root.timeWidth
            height: parent.height
            active: root.scoreLine

            sourceComponent: NotesLaneView {
                id: tabView

                objectName: "scoreLine"
                axis: timeAxis
                document: root.document
                guitar: true
                tablature: true
                clickWrites: root.mouseWriting
                twin: root.notesLaneItem
                rowHeight: height / Math.max(1, stringCount)
                gridDenominator: root.notesGridDen
                colourByString: rollState.byString
                stringHues: Theme.stringHues
                trackHues: Theme.trackHues
                surface: Theme.page
                lineColour: Theme.pageInk
                ink: Theme.pageInk
                accent: Theme.accentInk
                keyShade: Theme.accentWash
                warning: Theme.warning
                font.pixelSize: Theme.fontCaption
                activeFocusOnTab: true
                Accessible.role: Accessible.Pane
                Accessible.name: qsTr("Tablature")
                FocusRing {}
                onContextMenuRequested: (x, y, onNote, fretted, canAddHere) => {
                    root.openNotesMenu(tabView, x, y, onNote, fretted, canAddHere);
                }
            }
        }
        TimeCut {
            color: tabLine.color
        }
        MouseArea { // the wheel both ways, with any key
            anchors.fill: parent
            z: -1
            acceptedButtons: Qt.NoButton
            onWheel: event => root.wheel(event)
        }
        Rectangle {
            visible: timeAxis.cursorShown
            x: root.rollHead + timeAxis.cursorX - 1
            width: 2
            height: parent.height
            color: Theme.beatInk
        }
    }

    // The header (ADR-0488): the tabs, the track they show, the tools of the
    // open one and the panel's own buttons, in that order in every tab. What
    // does not fit is squeezed a step at a time, and at last the track and the
    // tools take a second row; nothing scrolls out of sight.
    Rectangle {
        id: head

        objectName: "lowerHead"

        readonly property bool folder: root.tabLook === "folder"
        readonly property HeadTools group: root.folded ? null
            : root.activeTab === "tracks" ? trackTools.item as HeadTools
            : root.activeTab === "piano-roll" ? rollTools.item as HeadTools
            : root.activeTab === "instrument" ? (instrumentEditor.caretOnDrums ? percussionLoader.item?.controls ?? null
                                                                               : instrumentTools.item as HeadTools)
            : root.activeTab === "rig" ? rigTools
            : root.activeTab === "effects" ? effectsTools.item as HeadTools : null
        /// The master in the header, where the tools fit beside it without words.
        readonly property real masterRoom: Theme.scaled(300) + 8
        readonly property bool withMaster: root.masterPosition === "header" && root.activeTab === "tracks" && !root.folded
                                           && free >= tabsWide(2) + contextWide
                                                   + (trackTools.item?.besideMaster ?? 0) + 6 + masterRoom
        readonly property real free: width - panelButtons.width - 14
        readonly property real contextWide: !context.shown ? 0 : 16 + trackChip.wide
        readonly property real contextLeast: !context.shown ? 0 : 14 + trackChip.least

        /// How tight it is: 0 all the words, 1 none in the buttons with options,
        /// 2 none in the tools, 3 nor in the other tabs, 4 nor the track's name,
        /// 5 a second row.
        readonly property int level: {
            if (root.folded)
                return free >= tabsWide(2) ? 0 : 3;
            const room = free - (withMaster ? masterRoom : 0);
            const ways = [tabsWide(2) + contextWide + toolsWide(0), tabsWide(2) + contextWide + toolsWide(1),
                          tabsWide(2) + contextWide + toolsWide(2), tabsWide(1) + contextWide + toolsWide(2),
                          tabsWide(1) + contextLeast + toolsWide(2)];
            const at = ways.findIndex(wide => wide <= room);
            return at < 0 ? 5 : at;
        }
        readonly property bool two: level === 5
        /// The same for the second row, which the tabs do not share.
        readonly property int below: {
            const ways = [contextWide + toolsWide(0), contextWide + toolsWide(1), contextWide + toolsWide(2),
                          contextLeast + toolsWide(2)];
            const at = ways.findIndex(wide => wide <= width - 8);
            return at < 0 ? 4 : at;
        }
        readonly property int names: (two || root.folded) ? (tabsWide(2) <= free ? 2 : tabsWide(1) <= free ? 1 : 0)
                                                          : level >= 3 ? 1 : 2
        readonly property int tight: two ? (below === 4 ? 3 : Math.min(below, 2)) : Math.min(level, 2)
        readonly property bool squeezed: two ? below >= 3 : level === 4

        /// What the tabs take with every name, with the open one's, or none.
        function tabsWide(names: int): real {
            let sum = tabRow.leftPadding;
            for (const tab of tabRow.children) {
                if (tab.wide !== undefined)
                    sum += tabRow.spacing + (names === 2 || (names === 1 && tab.chosen) ? tab.wide
                                             : names === 0 ? tab.least : tab.slim);
            }
            return sum;
        }
        function toolsWide(tight: int): real {
            return group ? group.wide(tight) + 6 : 0;
        }

        y: root.topRoom
        z: 1
        width: parent.width
        height: Theme.panelRow + (two ? tools.height + Theme.scaled(8) : 0)
        color: Theme.bar

        Rectangle {
            visible: head.folder
            width: parent.width
            height: Theme.panelRow
            color: Theme.tabWell

            Rectangle {
                y: parent.height - 1
                width: parent.width
                height: 1
                color: Theme.line
            }
        }
        Rectangle {
            y: parent.height - 1
            width: parent.width
            height: 1
            color: Theme.line
            visible: !head.folder || head.two
        }
        // Any gap of the header drags the panel's height, as its edge does,
        // which is the one the keyboard and a screen reader reach.
        Sizer { Accessible.ignored: true }

        Row {
            id: tabRow

            objectName: "lowerTabs"
            leftPadding: Theme.scaled(root.tabLook === "pill" ? 8 : 6)
            spacing: root.tabLook === "pill" ? 2 : 0

            Repeater {
                id: tabRepeater

                // One by one in a panel made in slices (ADR-0494).
                property int made: 0

                onItemAdded: ++made
                onItemRemoved: --made
                model: root.tabs

                delegate: PanelTab {
                    id: tab

                    required property string modelData
                    required property int index

                    objectName: ({ "tracks": "lowerTabTracks", "piano-roll": "lowerTabPianoRoll",
                                   "instrument": "lowerTabInstrument", "rig": "lowerTabRig",
                                   "effects": "lowerTabEffects" })[modelData] ?? ""
                    kind: modelData !== "instrument" ? modelData : root.instrumentKind
                    text: root.tabName(modelData)
                    texts: modelData === "instrument" ? Object.values(root.instrumentNames) : []
                    look: root.tabLook
                    names: head.names
                    chosen: root.activeTab === modelData
                    folded: root.folded
                    draggable: root.docked
                    opacity: root.draggedTab === modelData ? 0.35 : 1
                    tip: KeyMap.tip(!chosen || !root.folds ? root.tabAbout(modelData)
                                    : root.folded ? qsTr("%1. Click to unfold").arg(text) : qsTr("%1. Click to fold").arg(text),
                                    KeyMap.labels[PanelNames.command(modelData)] ?? "")
                    onClicked: chosen && root.folds ? root.toggleFold() : root.tabRequested(modelData)
                    onHoveredChanged: {
                        if (hovered) {
                            resting.tab = modelData;
                            resting.restart();
                        } else if (resting.tab === modelData) {
                            resting.stop();
                        }
                    }
                    onMenuRequested: {
                        if (root.docked)
                            root.tabMenuRequested(modelData, tab);
                    }
                    onDragMoved: scenePoint => {
                        root.draggedTab = modelData;
                        root.tabDragged(modelData, scenePoint);
                    }
                    onDropped: scenePoint => {
                        root.draggedTab = "";
                        root.tabDropped(modelData, scenePoint);
                    }
                    Keys.onLeftPressed: root.stepTab(index, -1)
                    Keys.onRightPressed: root.stepTab(index, 1)
                }
            }
        }
        // Where a tab dragged over the tabs would go.
        Rectangle {
            visible: root.dropBefore >= 0
            x: root.dropBefore - 1
            y: Theme.scaled(8)
            width: 2
            height: Theme.scaled(26)
            radius: 1
            color: Theme.accentInk
        }

        Item {
            id: context

            readonly property bool shown: !root.folded && root.activeTab !== "tracks" && trackChip.name.length > 0

            visible: shown
            x: head.two ? 2 : tabRow.width + 8
            y: head.two ? Theme.panelRow + Theme.scaled(3) : 0
            width: head.squeezed ? head.contextLeast : head.contextWide
            height: head.two ? Theme.toolSmall : Theme.panelRow

            Rectangle {
                visible: !head.two
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: Theme.scaled(16)
                color: Theme.line
            }
            HeadTrack {
                id: trackChip

                readonly property var desk: root.activeTab === "effects" ? effectsPaneLoader.item : null
                readonly property int channel: desk ? desk.channel : root.document?.caretTrack ?? -1

                x: Theme.scaled(8)
                anchors.verticalCenter: parent.verticalCenter
                squeezed: head.squeezed
                name: channel >= 0 ? root.document?.trackNames[channel] ?? "" : desk ? desk.nameOf(channel) : ""
                names: (root.document?.trackNames ?? []).concat(desk ? desk.buses.map(bus => desk.nameOf(bus)) : [])
                path: channel >= 0 ? Icons.instrument(root.document?.tracks[channel]?.icon ?? "")
                                   : desk ? desk.channelIcon(channel) : ""
                solid: channel >= 0
                hue: channel >= 0 ? Theme.trackHue(channel) : Theme.accentInk
                opened: trackMenu.opened
                onStepped: delta => root.stepTrack(delta)
                onListRequested: trackMenu.opened ? trackMenu.close() : trackMenu.openBy(trackChip)
                onIconRequested: {
                    if (channel >= 0)
                        caretIcons.made().openFor(channel, trackChip);
                }
            }
        }

        Item {
            id: masterHeader

            visible: head.withMaster
            width: Theme.scaled(300)
            height: Theme.toolSmall
            x: tools.x - width - 8
            y: (Theme.panelRow - height) / 2
        }

        // The tools of the open tab: at the end of the first row, or the second.
        Item {
            id: tools

            objectName: "lowerTools"
            readonly property real most: head.width - (head.two ? (head.squeezed ? head.contextLeast : head.contextWide) + 8
                                                                : 0)

            visible: !root.folded
            width: head.group?.width ?? 0
            height: head.two ? Math.max(Theme.toolSmall, head.group?.height ?? 0) : Theme.toolSmall
            x: head.two ? parent.width - width - 6 : panelButtons.x - width - 8
            y: head.two ? Theme.panelRow + Theme.scaled(3) : (Theme.panelRow - height) / 2

            component Group: HeadTools {
                tight: head.tight
                most: tools.most
            }
            /// The tools of a tab, made as it first shows and then kept.
            component TabTools: Loader {
                required property string tab
                property bool kept: false

                active: root.activeTab === tab || kept
                asynchronous: root.activeTab !== tab
                visible: item !== null && head.group === item
                onLoaded: kept = true
            }

            TabTools {
                id: trackTools

                tab: "tracks"
                sourceComponent: Group {
                    id: trackToolsRow

                    readonly property TracksPane pane: tracksPaneLoader.item
                    readonly property bool masterShown: masterButton.shown
                    /// What they take without words with the master beside them.
                    readonly property real besideMaster: wide(2, masterButton)

                    HeadChoice {
                        objectName: "tracksTimeline"
                        labels: [qsTr("Timeline"), qsTr("Table")]
                        symbols: [Icons.timeline, Icons.table]
                        hints: [qsTr("The mix, and the shape of the song"), qsTr("What every track is set to, to compare them")]
                        currentIndex: trackSettings.timeline ? 0 : 1
                        onActivated: index => trackSettings.timeline = index === 0
                    }
                    HeadZoom {
                        prefix: "tracks"
                        tight: head.tight
                        shown: trackSettings.timeline
                        onZoomOut: trackToolsRow.pane?.zoom(1 / 1.5)
                        onZoomIn: trackToolsRow.pane?.zoom(1.5)
                        onShowAll: trackToolsRow.pane?.showWholeSong()
                    }
                    HeadTool {
                        objectName: "lowerAddTrackButton"
                        shown: root.document !== null
                        path: Icons.plus
                        text: qsTr("Add track")
                        onClicked: root.addTrackRequested()
                    }
                    HeadTool {
                        id: masterButton

                        objectName: "masterButton"
                        shown: root.masterPosition === "button" || (root.masterPosition === "header" && !head.withMaster)
                        onShownChanged: {
                            if (!shown)
                                masterPopup.close();
                        }
                        path: Icons.sound
                        text: qsTr("Master")
                        opens: true
                        checked: masterPopup.opened
                        onClicked: masterPopup.opened ? masterPopup.close() : masterPopup.openBy(masterButton)
                    }
                    HeadTool {
                        id: tracksView

                        objectName: "tracksView"
                        path: Icons.layers
                        text: qsTr("View")
                        tip: qsTr("What the tracks show")
                        opens: true
                        checked: tracksMenu.opened
                        onClicked: tracksMenu.opened ? tracksMenu.close() : tracksMenu.popup(tracksView, 0, height + 4)
                    }
                }
            }

            TabTools {
                id: rollTools

                tab: "piano-roll"
                sourceComponent: Group {
                    RollTools {
                        roll: rollState
                        lane: root.notesLaneItem
                        icon: root.caretIcon
                    }
                    HeadChoice {
                        objectName: "lowerNotesModeToggle"
                        labels: [qsTr("Written"), qsTr("Played")]
                        symbols: [Icons.written, Icons.played]
                        hints: [KeyMap.tip(qsTr("Edit written notes and rhythm"), KeyMap.labels["roll.togglePlayedMode"] ?? ""),
                                KeyMap.tip(qsTr("Edit played start and length"), KeyMap.labels["roll.togglePlayedMode"] ?? "")]
                        currentIndex: root.lanes?.playedMode ? 1 : 0
                        onActivated: index => {
                            if (root.lanes)
                                root.lanes.playedMode = index === 1;
                        }
                    }
                    HeadSplit {
                        id: quantizeGroup

                        objectName: "lowerQuantizeGroup"
                        actionName: "lowerQuantizeButton"
                        optionsName: "lowerQuantizeOptionsButton"
                        path: Icons.quantize
                        text: qsTr("Quantize")
                        tip: KeyMap.tip(qsTr("Quantize played starts"), KeyMap.labels["roll.quantize"] ?? "")
                        optionsTip: qsTr("Quantize options")
                        enabled: root.document !== null
                        opened: quantizePopup.opened
                        onTriggered: root.document.quantizePlayedStarts(1, root.lanes?.quantizeGridDen ?? 16,
                                                                       root.lanes?.quantizeStrength ?? 1.0,
                                                                       root.lanes?.quantizeSwing ?? 0.0)
                        onOptionsClicked: quantizePopup.opened ? quantizePopup.close() : quantizePopup.openBy(quantizeGroup.optionsButton)
                    }
                    HeadSplit {
                        id: humanizeGroup

                        objectName: "lowerHumanizeGroup"
                        actionName: "lowerHumanizeButton"
                        optionsName: "lowerHumanizeOptionsButton"
                        path: Icons.humanize
                        text: qsTr("Humanize")
                        tip: KeyMap.tip(qsTr("Humanize notes"), KeyMap.labels["roll.humanize"] ?? "")
                        optionsTip: qsTr("Humanize options")
                        enabled: root.document !== null
                        opened: humanizePopup.opened
                        onTriggered: root.document.humanizeSelectedNotes(root.lanes?.humanizeAmount ?? 0.35)
                        onOptionsClicked: humanizePopup.opened ? humanizePopup.close() : humanizePopup.openBy(humanizeGroup.optionsButton)
                    }
                    HeadZoom {
                        prefix: "lower"
                        tight: head.tight
                        canZoomOut: timeAxis.canZoomOut
                        canZoomIn: timeAxis.canZoomIn
                        onZoomOut: timeAxis.zoomOut()
                        onZoomIn: timeAxis.zoomIn()
                        onShowAll: timeAxis.showWholeSong()
                    }
                    HeadTool {
                        id: rollShowButton

                        objectName: "rollShowButton"
                        path: Icons.layers
                        text: qsTr("View")
                        tip: marked ? qsTr("Lanes (folded lanes contain automation points)")
                                    : qsTr("What the piano roll shows, and the height of its rows")
                        opens: true
                        marked: root.lanes?.hasHiddenWithPoints ?? false
                        checked: rollShowMenu.opened
                        onClicked: rollShowMenu.opened ? rollShowMenu.close()
                                                       : rollShowMenu.popup(rollShowButton, 0, height + 4)
                    }
                }
            }

            TabTools {
                id: instrumentTools

                tab: "instrument"
                sourceComponent: Group {
                    HeadTool {
                        objectName: "lowerInstrumentEdit"
                        path: Icons.strokeEdit
                        text: qsTr("Edit")
                        tip: qsTr("Write the notes pressed at the caret, or take them away")
                        enabled: !root.playing
                        checked: enabled && (root.instrumentPane?.editing ?? false)
                        onClicked: root.instrumentPane.editing = !root.instrumentPane.editing
                    }
                    HeadTool {
                        id: instrumentShowButton

                        objectName: "lowerInstrumentShowButton"
                        path: Icons.layers
                        text: qsTr("View")
                        tip: qsTr("What the instrument looks like and what it shows")
                        opens: true
                        checked: root.instrumentPane?.menuOpen ?? false
                        onClicked: root.instrumentPane?.toggleMenu(instrumentShowButton)
                    }
                }
            }

            // The kit brings its own (PercussionControls).
            Item {
                id: percussionTools

                visible: root.activeTab === "instrument" && instrumentEditor.caretOnDrums
                width: parent.width
                height: parent.height
            }

            Group {
                id: rigTools

                visible: head.group === rigTools
                // The rig's name and its menu are in the rig's own bar.
                // One for each rig of a track that has several, the one that
                // plays at the caret marked.
                Repeater {
                    model: root.activeTab === "rig" && root.rig !== null && root.rig.rigs.length > 1 ? root.rig.rigs : []

                    delegate: HeadTool {
                        required property var modelData

                        objectName: "lowerRigChip"
                        keepsWord: true
                        widest: Theme.scaled(120)
                        text: modelData.name
                        checked: modelData.shown
                        marked: modelData.playing
                        tip: modelData.playing
                             ? qsTr("Rig %1, %2, the song plays it here").arg(modelData.name).arg(modelData.note)
                             : qsTr("Rig %1, %2").arg(modelData.name).arg(modelData.note)
                        onClicked: root.rig.showRig(modelData.id)
                    }
                }
            }

            Loader {
                id: effectsTools

                active: root.activeTab === "effects" && root.effects !== null
                sourceComponent: EffectsBar {
                    objectName: "effectsTools"
                    desk: effectsPaneLoader.item
                    tight: head.tight
                    most: tools.most
                }
            }
        }

        // The panel's own buttons, always in view.
        Row {
            id: panelButtons

            objectName: "lowerPanelButtons"
            anchors.right: parent.right
            anchors.rightMargin: 6
            y: (Theme.panelRow - height) / 2
            height: Theme.toolSmall

            Item {
                visible: root.docked && !root.folded
                width: Theme.scaled(8)
                height: parent.height

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: Theme.scaled(16)
                    color: Theme.line
                }
            }
            PanelFold {
                objectName: "lowerFold"
                visible: root.folds && (root.foldLook === "panel" || root.foldLook === "round")
                anchors.verticalCenter: parent.verticalCenter
                look: root.foldLook
                folded: root.folded
                onClicked: root.toggleFold()
            }
            IconButton {
                id: menuButton

                readonly property bool menuOpen: root.menuShown

                objectName: "lowerPanelMenuButton"
                visible: root.docked
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: Theme.scaled(5)
                iconPath: Icons.more
                tip: qsTr("The panel: its window, its size and its settings")
                onClicked: root.tabMenuRequested(root.activeTab, menuButton)
            }
            IconButton {
                objectName: "lowerClose"
                visible: root.docked && !root.atBottom
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: Theme.scaled(5)
                iconPath: Icons.close
                tip: qsTr("Close")
                keys: KeyMap.labels[PanelNames.command(root.activeTab)] ?? ""
                onClicked: root.closeRequested()
            }
        }
    }

    // The top edge, dragged to give the panel its height; with the keyboard
    // on it, Up and Down do (ADR-0235).
    Item {
        id: edge

        objectName: "lowerPanelEdge"
        z: 2
        y: root.topRoom - 4
        width: parent.width
        height: 8
        visible: root.folds
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Height of the lower panel")
        Keys.onUpPressed: root.folded ? root.toggleFold() : root.heightChosen(root.height + 16)
        Keys.onDownPressed: {
            if (!root.folded)
                root.pull(root.height - 16, root.height);
        }

        Sizer {
            id: edgeSizer
        }
        Rectangle {
            y: 4
            width: parent.width
            height: edge.activeFocus || edgeSizer.containsMouse || edgeSizer.pressed || grip.dragged ? 2 : 1
            color: height > 1 ? Theme.accentInk : Theme.line
        }
    }
    PanelFold {
        id: grip

        property real from: 0
        property real tall: 0

        objectName: "lowerGrip"
        z: 3
        look: "grip"
        visible: root.folds && root.foldLook === "grip"
        x: Math.round((parent.width - width) / 2)
        y: root.topRoom - height + 1
        folded: root.folded
        dragged: gripDrag.active
        onClicked: root.toggleFold()

        DragHandler {
            id: gripDrag

            target: null
            xAxis.enabled: false
            onActiveChanged: {
                if (active) {
                    grip.from = centroid.scenePressPosition.y;
                    grip.tall = root.height;
                }
            }
            onCentroidChanged: {
                if (active)
                    root.pull(grip.tall + grip.from - centroid.scenePosition.y, grip.tall);
            }
        }
    }
    // At a side it has no edge of its own to drag, only a line.
    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
        visible: !root.folds
    }

    component Sizer: MouseArea {
        property real from: 0
        property real tall: 0
        property bool moved: false

        anchors.fill: parent
        enabled: root.folds
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeVerCursor
        // A double click gives it all the height, or the one it had.
        onDoubleClicked: root.scoreFoldRequested(!root.scoreFolded)
        onPressed: mouse => {
            from = mapToItem(null, mouse.x, mouse.y).y;
            tall = root.height;
            moved = false;
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return;
            const by = from - mapToItem(null, mouse.x, mouse.y).y;
            if (!moved && Math.abs(by) < 4)
                return;
            moved = true;
            root.pull(tall + by, tall);
        }
    }

    // The tracks of the song, to show another; in the Effects tab the buses
    // and the master too.
    LaterMenu {
        id: trackMenu

        sourceComponent: TrackMenu {
            objectName: "lowerTrackMenu"
            document: root.document
            channel: trackChip.channel
            desk: trackChip.desk
            onTrackRequested: channel => root.showTrack(channel)
            onIconRequested: track => caretIcons.made().openFor(track, trackChip)
        }
    }

    LaterMenu {
        id: tracksMenu

        sourceComponent: AppMenu {
            objectName: "tracksViewMenu"
            title: qsTr("Tracks")

            MenuTiles {
                readonly property var heights: [0, 30, 44, 72]

                objectName: "tracksRowHeights"
                shown: trackSettings.timeline
                title: qsTr("Height of the rows")
                tiles: [qsTr("Auto"), qsTr("Low"), qsTr("Medium"), qsTr("Tall")].map(
                           (name, at) => ({ name: name, icon: Icons.rowHeights[at] }))
                current: heights.indexOf(trackSettings.rowHeight)
                onPicked: index => trackSettings.rowHeight = heights[index]
            }
            AppMenuItem {
                objectName: "tracksVolumes"
                text: qsTr("Volume changes over the notes")
                iconPath: Icons.changes
                shown: trackSettings.timeline
                turns: true
                chosen: trackSettings.volumes
                onTriggered: trackSettings.volumes = !trackSettings.volumes
            }
            AppMenuSeparator {
                visible: trackSettings.timeline
                height: visible ? implicitHeight : 0
            }
            AppMenuItem {
                objectName: "tracksSettings"
                text: qsTr("Tracks settings…")
                iconPath: Icons.gear
                onTriggered: root.settingsRequested("masterPosition")
            }
        }
    }

    LaterMenu {
        id: rollShowMenu

        visible: root.rollShown
        sourceComponent: RollShowMenu {
            readonly property AppMenu lanes: AppMenu {
                id: lanesMenu
                objectName: "lowerLanesMenu"
                title: qsTr("Lanes")
                previewTitle: root.effectsTrackName
                previewIcon: Icons.trackList

                // The effects of the caret's track, with a map for each of their
                // parameters: listed as the menu opens, not at every edit.
                property var trackEffects: []

                onAboutToShow: {
                    trackEffects = root.document && root.document.caretTrack >= 0
                                   ? root.document.trackEffectParameters(root.document.caretTrack)
                                   : [];
                    fitWidth();
                }

                MenuRows {
                    menu: lanesMenu
                    model: root.lanes

                    delegate: AppMenuItem {
                        required property string lane
                        required property string name
                        required property bool shown
                        required property bool hasPoints

                        text: name
                        previewTitle: chosen ? qsTr("Hide %1").arg(name) : qsTr("Show %1").arg(name)
                        previewDetail: root.effectsTrackName
                        previewIcon: chosen ? Icons.eyeOff : Icons.eye
                        chosen: shown
                        marked: !shown && hasPoints
                        onTriggered: root.lanes.show(lane, !shown)
                    }
                }
                AppMenuSeparator {}
                AppMenu {
                    id: effectParametersMenu
                    previewTitle: root.effectsTrackName
                    previewIcon: Icons.tuning

                    title: qsTr("Effect parameters")
                    enabled: lanesMenu.trackEffects.length > 0

                    Instantiator {
                        model: lanesMenu.trackEffects

                        delegate: AppMenu {
                            id: fxMenu

                            required property var modelData
                            readonly property var effectData: modelData
                            readonly property var activeParams: effectData.parameters.filter(
                                p => p.active)
                            readonly property var moreParams: effectData.parameters.filter(
                                p => !p.active)

                            title: effectData.bypassed
                                   ? qsTr("%1 (bypassed)").arg(effectData.title)
                                   : effectData.title

                            Instantiator {
                                model: fxMenu.activeParams

                                delegate: AppMenuItem {
                                    required property var modelData
                                    readonly property string fxId: "effect:"
                                                                 + fxMenu.effectData.effectId + ":"
                                                                 + modelData.name
                                    readonly property bool laneShown: root.lanes !== null
                                                                      && root.lanes.isShown(fxId)

                                    text: modelData.label
                                    previewTitle: chosen ? qsTr("Hide %1").arg(text) : qsTr("Show %1").arg(text)
                                    previewDetail: fxMenu.title
                                    chosen: laneShown
                                    marked: !laneShown && modelData.hasPoints
                                    onTriggered: root.lanes.toggleEffectLane(
                                                     fxMenu.effectData.effectId, modelData.name)
                                }
                                onObjectAdded: (index, object) => fxMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => fxMenu.removeItem(object)
                            }
                            Instantiator {
                                model: fxMenu.moreParams.length > 0 ? [fxMenu.moreParams] : []

                                delegate: AppMenu {
                                    id: moreBandsSubmenu

                                    required property var modelData
                                    readonly property var bandList: modelData

                                    title: qsTr("More bands")

                                    Instantiator {
                                        model: moreBandsSubmenu.bandList

                                        delegate: AppMenuItem {
                                            required property var modelData
                                            readonly property string fxId: "effect:"
                                                                         + fxMenu.effectData.effectId
                                                                         + ":" + modelData.name
                                            readonly property bool laneShown: root.lanes !== null
                                                                              && root.lanes.isShown(fxId)

                                            text: modelData.label
                                            previewTitle: chosen ? qsTr("Hide %1").arg(text) : qsTr("Show %1").arg(text)
                                            previewDetail: fxMenu.title
                                            chosen: laneShown
                                            marked: !laneShown && modelData.hasPoints
                                            onTriggered: root.lanes.toggleEffectLane(
                                                             fxMenu.effectData.effectId,
                                                             modelData.name)
                                        }
                                        onObjectAdded: (index, object) => moreBandsSubmenu.insertItem(
                                                                              index, object)
                                        onObjectRemoved: (index, object) => moreBandsSubmenu.removeItem(
                                                                                object)
                                    }
                                }
                                onObjectAdded: (index, object) => fxMenu.insertMenu(fxMenu.count,
                                                                                    object)
                                onObjectRemoved: (index, object) => fxMenu.removeMenu(object)
                            }
                        }
                        onObjectAdded: (index, object) => effectParametersMenu.insertMenu(index, object)
                        onObjectRemoved: (index, object) => effectParametersMenu.removeMenu(object)
                    }
                }
            }

            objectName: "rollShowMenu"
            roll: rollState
            lane: root.notesLaneItem
            tour: root.tourOpen
            onTourToggled: root.tourOpen = !root.tourOpen
            Component.onCompleted: insertMenu(0, lanesMenu)
        }
    }

    LaterMenu {
        id: masterPopup

        // What is in it is the master of the tracks, which needs its place.
        active: (trackTools.item?.masterShown ?? false) || status === Loader.Ready
        visible: root.activeTab === "tracks"
        sourceComponent: Sheet {
            id: masterSheet

            readonly property Item host: masterPopupHost

            x: (parent?.width ?? 0) - width
            y: (parent?.height ?? 0) + 4
            width: Math.min(Theme.scaled(340), root.width - 12)
            height: Theme.scaled(44) + topPadding + bottomPadding
            margins: 6
            padding: 6
            focus: true
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
            exit: null

            Item {
                id: masterPopupHost

                anchors.fill: parent
                visible: masterSheet.visible
            }
        }
    }

    component MasterPlace: AppMenuItem {
        required property string place

        chosen: root.masterPosition === place
        onTriggered: root.masterPositionChosen(place)
    }

    LaterMenu {
        id: masterMenu

        visible: root.activeTab === "tracks"
        sourceComponent: AppMenu {
            objectName: "masterPositionMenu"
            title: qsTr("Master position")

            MasterPlace { text: qsTr("In the corner"); place: "corner" }
            MasterPlace { text: qsTr("Below the tracks"); place: "bottom" }
            MasterPlace { text: qsTr("Above the tracks"); place: "top" }
            MasterPlace { text: qsTr("In the header"); place: "header" }
            MasterPlace { text: qsTr("A button only"); place: "button" }
        }
    }

    LaterMenu {
        id: quantizePopup

        visible: root.rollShown
        sourceComponent: Sheet {
            id: quantizeSheet

            objectName: "lowerQuantizePopup"
            x: (parent?.width ?? 0) - width
            y: -height - 6
            margins: 8
            width: Theme.scaled(338)
            focus: true
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

            contentItem: ColumnLayout {
                spacing: 10

                Label {
                    text: qsTr("Quantize options")
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }

                Loader {
                    Layout.fillWidth: true
                    active: quantizeSheet.visible
                    sourceComponent: TimingPreview {
                        objectName: "quantizeTimingPreview"
                        humanize: false
                        amount: root.lanes?.quantizeStrength ?? 1
                        swing: root.lanes?.quantizeSwing ?? 0
                        division: root.lanes?.quantizeGridDen ?? 16
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Grid")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                    }

                    GridLayout {
                        columns: 3
                        columnSpacing: 6
                        rowSpacing: 6

                        Repeater {
                            model: [
                                { den: 4, label: qsTr("1/4") },
                                { den: 8, label: qsTr("1/8") },
                                { den: 12, label: qsTr("1/8T") },
                                { den: 16, label: qsTr("1/16") },
                                { den: 24, label: qsTr("1/16T") },
                                { den: 32, label: qsTr("1/32") }
                            ]

                            delegate: Chip {
                                required property var modelData

                                objectName: "quantizeGrid_" + modelData.den
                                Layout.preferredWidth: Theme.scaled(61)
                                text: modelData.label
                                on: root.lanes ? root.lanes.quantizeGridDen === modelData.den
                                               : modelData.den === 16
                                Accessible.role: Accessible.RadioButton
                                Accessible.name: modelData.label
                                onClicked: {
                                    if (root.lanes)
                                        root.lanes.quantizeGridDen = modelData.den;
                                }
                            }
                        }
                    }
                }

                PercentControl {
                    title: qsTr("Strength (%)")
                    sliderObjectName: "quantizeStrengthSlider"
                    stepperObjectName: "quantizeStrengthStepper"
                    percent: root.lanes ? Math.round(root.lanes.quantizeStrength * 100) : 100
                    onEdited: nextPercent => {
                        if (root.lanes)
                            root.lanes.quantizeStrength = nextPercent / 100.0;
                    }
                }

                PercentControl {
                    title: qsTr("Swing (%)")
                    sliderObjectName: "quantizeSwingSlider"
                    stepperObjectName: "quantizeSwingStepper"
                    percent: root.lanes ? Math.round(root.lanes.quantizeSwing * 100) : 0
                    onEdited: nextPercent => {
                        if (root.lanes)
                            root.lanes.quantizeSwing = nextPercent / 100.0;
                    }
                }
            }
        }
    }

    LaterMenu {
        id: humanizePopup

        visible: root.rollShown
        sourceComponent: Sheet {
            id: humanizeSheet

            objectName: "lowerHumanizePopup"
            x: (parent?.width ?? 0) - width
            y: -height - 6
            margins: 8
            width: Theme.scaled(338)
            focus: true
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

            contentItem: ColumnLayout {
                spacing: 10

                Label {
                    text: qsTr("Humanize options")
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }

                Loader {
                    Layout.fillWidth: true
                    active: humanizeSheet.visible
                    sourceComponent: TimingPreview {
                        objectName: "humanizeTimingPreview"
                        humanize: true
                        amount: root.lanes?.humanizeAmount ?? 0.35
                    }
                }

                PercentControl {
                    title: qsTr("Amount (%)")
                    sliderObjectName: "humanizeAmountSlider"
                    stepperObjectName: "humanizeAmountStepper"
                    percent: root.lanes ? Math.round(root.lanes.humanizeAmount * 100) : 35
                    onEdited: nextPercent => {
                        if (root.lanes)
                            root.lanes.humanizeAmount = nextPercent / 100.0;
                    }
                }
            }
        }
    }

    // The tracks visibility and mix list, shown under the Tracks tab.
    Loader {
        id: tracksPaneLoader

        objectName: "tracksPaneLoader"
        y: root.paneTop
        width: visible ? root.width : root.restedPane.width
        height: visible ? root.paneHeight : root.restedPane.height
        active: false
        visible: root.activeTab === "tracks" && root.paned
        onVisibleChanged: if (!visible) root.paneHides()
        sourceComponent: TracksPane {
            objectName: "tracksPane"
            masterPlace: root.masterPosition
            masterHost: head.withMaster ? masterHeader
                        : trackTools.item?.masterShown ? masterPopup.item?.host ?? null : null
            onMasterMenuRequested: under => {
                if (under)
                    masterMenu.popup(under, 0, under.height);
                else
                    masterMenu.popup();
            }
            position: root.cursorSeconds
            speed: root.cursorSpeed
            playing: root.playing
            settings: trackSettings
            meters: root.meters
            onSeekRequested: seconds => root.seekRequested(seconds)
            document: root.document
            onMixLaneRequested: (track, parameter) => root.mixLaneRequested(track, parameter)
            onEffectsRequested: track => root.effectsRequested(track)
            onTuningRequested: track => root.tuningRequested(track)
            onAddTrackRequested: root.addTrackRequested()
        }
    }

    Loader {
        id: percussionLoader

        objectName: "percussionLoader"
        y: root.paneTop
        width: parent.width
        height: root.paneHeight
        active: root.activeTab === "instrument" && instrumentEditor.caretOnDrums
        visible: active && root.paned
        sourceComponent: PercussionPane {
            toolbarHost: percussionTools
            tight: head.tight
            toolRoom: tools.most
            document: root.document
            position: root.playing && root.cursorSeconds >= 0 ? root.cursorSeconds * root.cursorSpeed : -1
            onAudition: midi => root.noteAuditionRequested(midi, false)
            microphones: root.drumMicrophones
            onMicrophoneMoved: (controller, level) => root.microphoneMoved(controller, level)
        }
    }

    // The instrument of the caret's track (ADR-0497).
    Loader {
        id: instrumentPaneLoader

        objectName: "instrumentPaneLoader"
        y: root.paneTop
        width: parent.width
        height: root.paneHeight
        active: false
        visible: root.activeTab === "instrument" && root.paned && !instrumentEditor.caretOnDrums
        sourceComponent: InstrumentPane {
            document: root.document
            editor: instrumentEditor
            axis: timeAxis
            lanes: root.lanes
            title: root.tabName("instrument")
            kind: root.instrumentKind
            playing: root.playing
            onAudition: (midi, string, fret, rings, soft) => root.instrumentNoteRequested(midi, string, fret, rings, soft)
        }
    }

    // The guitar rig of the caret's track, shown under the Rig tab
    // (ADR-0441); made only while the tab shows.
    Loader {
        id: rigPaneLoader

        objectName: "rigPaneLoader"
        y: root.paneTop
        width: parent.width
        height: root.paneHeight
        active: root.activeTab === "rig" && root.rig !== null
        visible: active && root.paned
        sourceComponent: RigPane {
            objectName: "rigPane"
            editor: root.rig
            trackName: root.effectsTrackName
            meters: root.meters
            onEffectsRequested: root.tabRequested("effects")
        }
    }

    // The chain of effects of the caret's track, a bus or the master, shown
    // under the Effects tab (ADR-0413); made when the tab first shows.
    Loader {
        id: effectsPaneLoader

        objectName: "effectsPaneLoader"
        y: root.paneTop
        width: visible ? root.width : root.restedPane.width
        height: visible ? root.paneHeight : root.restedPane.height
        active: false
        visible: root.activeTab === "effects" && root.paned
        onVisibleChanged: if (!visible) root.paneHides()
        sourceComponent: EffectsConsole {
            objectName: "effectsConsole"
            panel: root
            editor: root.effects
            trackName: root.effectsTrackName
            meters: root.meters
            rigName: root.effects.chain === "track" && root.rig !== null && root.rig.hasRig
                     ? root.rig.rigName : ""
            onRigRequested: root.tabRequested("rig")
        }
    }

    /// Opens the menu of the notes over `lane` at (`x`, `y`).
    function openNotesMenu(lane: Item, x: real, y: real, onNote: bool, fretted: bool, canAddHere: bool) {
        const menu = notesMenu.made();
        menu.targetLane = lane;
        menu.overNote = onNote;
        menu.fretted = fretted;
        menu.canAddHere = canAddHere;
        menu.popup(lane, x, y);
    }
    LaterMenu {
        id: notesMenu

        sourceComponent: AppMenu {
            id: notesContextMenu

            property var selectedNote: ({})
            property int selectedCount: 0
            onAboutToShow: {
                selectedCount = root.document?.rollSelectionCount ?? 0;
                selectedNote = overNote && root.document ? root.document.selectedNotePreview() : ({});
            }
            previewTitle: selectedNote.pitch ?? (selectedCount > 1 ? qsTr("Selected notes: %1").arg(selectedCount)
                                                             : root.effectsTrackName)
            previewDetail: selectedNote.pitch ? [selectedNote.length, qsTr("Velocity %1").arg(selectedNote.velocity)].join(" · ") : ""
            previewIcon: Icons.notesByClick
            property var targetLane: null
            property bool overNote: false
            property bool fretted: false
            property bool canAddHere: false

            AppMenuItem {
                command: "roll.delete"
                previewTitle: notesContextMenu.previewTitle
                previewDetail: text
                previewIcon: Icons.trash
                text: qsTr("Delete note")
                shown: notesContextMenu.overNote
                onTriggered: {
                    if (root.document)
                        root.document.removeRollSelection();
                }
            }
            AppMenuItem {
                command: "roll.stringUp"
                text: qsTr("Move to string above")
                shown: notesContextMenu.overNote && notesContextMenu.fretted
                enabled: notesContextMenu.fretted
                onTriggered: {
                    if (root.document)
                        root.document.shiftRollString(true);
                }
            }
            AppMenuItem {
                command: "roll.stringDown"
                text: qsTr("Move to string below")
                shown: notesContextMenu.overNote && notesContextMenu.fretted
                enabled: notesContextMenu.fretted
                onTriggered: {
                    if (root.document)
                        root.document.shiftRollString(false);
                }
            }
            AppMenuItem {
                command: "edit.copy"
                text: qsTr("Copy")
                shown: notesContextMenu.overNote
                onTriggered: {
                    if (notesContextMenu.targetLane)
                        notesContextMenu.targetLane.copyNotes();
                }
            }
            AppMenuItem {
                command: "roll.transposeUp"
                previewTitle: notesContextMenu.selectedNote.pitchUp ?? text
                previewDetail: notesContextMenu.previewTitle
                text: qsTr("Transpose up")
                shown: notesContextMenu.overNote
                onTriggered: {
                    if (root.document)
                        root.document.transposeSelection(1);
                }
            }
            AppMenuItem {
                command: "roll.transposeDown"
                previewTitle: notesContextMenu.selectedNote.pitchDown ?? text
                previewDetail: notesContextMenu.previewTitle
                text: qsTr("Transpose down")
                shown: notesContextMenu.overNote
                onTriggered: {
                    if (root.document)
                        root.document.transposeSelection(-1);
                }
            }
            AppMenuItem {
                command: "edit.chooseFrets"
                text: qsTr("Choose strings and frets")
                shown: notesContextMenu.overNote
                enabled: notesContextMenu.fretted
                onTriggered: {
                    if (root.document)
                        root.document.chooseFrets();
                }
            }
            AppMenuItem {
                command: "roll.quantize"
                previewIcon: Icons.quantize
                previewTitle: qsTr("1/%1 · %2 %").arg(root.lanes?.quantizeGridDen ?? 16)
                                                 .arg(Math.round((root.lanes?.quantizeStrength ?? 1) * 100))
                previewDetail: qsTr("Swing %1 %").arg(Math.round((root.lanes?.quantizeSwing ?? 0) * 100))
                text: qsTr("Quantize played starts")
                shown: notesContextMenu.overNote
                onTriggered: {
                    if (root.document) {
                        const den = root.lanes ? root.lanes.quantizeGridDen : 16;
                        const strength = root.lanes ? root.lanes.quantizeStrength : 1.0;
                        const swing = root.lanes ? root.lanes.quantizeSwing : 0.0;
                        root.document.quantizePlayedStarts(1, den, strength, swing);
                    }
                }
            }
            AppMenuItem {
                command: "roll.humanize"
                previewIcon: Icons.humanize
                previewTitle: qsTr("%1 %").arg(Math.round((root.lanes?.humanizeAmount ?? 0.35) * 100))
                previewDetail: notesContextMenu.previewTitle
                text: qsTr("Humanize notes")
                shown: notesContextMenu.overNote
                onTriggered: {
                    if (root.document) {
                        root.document.humanizeSelectedNotes(
                            root.lanes ? root.lanes.humanizeAmount : 0.35);
                    }
                }
            }
            AppMenuItem {
                command: "roll.resetTiming"
                text: qsTr("Reset played timing to notation")
                shown: notesContextMenu.overNote
                enabled: root.document ? root.document.hasCustomSelectedTiming : false
                onTriggered: {
                    if (root.document)
                        root.document.resetSelectedTiming();
                }
            }
            AppMenuItem {
                text: qsTr("Add note here")
                shown: !notesContextMenu.overNote
                enabled: notesContextMenu.canAddHere
                onTriggered: {
                    if (notesContextMenu.targetLane)
                        notesContextMenu.targetLane.addContextNote();
                }
            }
            AppMenuItem {
                command: "edit.paste"
                text: qsTr("Paste")
                shown: !notesContextMenu.overNote || (root.document?.canPasteNotes ?? false)
                enabled: (root.document?.canPasteNotes || root.document?.canPaste) ?? false
                onTriggered: {
                    if (notesContextMenu.targetLane)
                        notesContextMenu.targetLane.pasteAtContext();
                }
            }
            AppMenuSeparator {}
            AppMenuItem {
                command: "roll.togglePlayedMode"
                previewTitle: chosen ? qsTr("Off") : text
                previewIcon: Icons.pianoRoll
                text: qsTr("Edit played timing")
                chosen: root.lanes ? root.lanes.playedMode : false
                onTriggered: {
                    if (root.lanes)
                        root.lanes.playedMode = !root.lanes.playedMode;
                }
            }
        }
    }

    // The piano roll, made when its tab first shows and then kept (ADR-0496).
    Loader {
        id: rollPaneLoader

        objectName: "rollPaneLoader"
        anchors.fill: parent
        active: false
        visible: root.rollShown && root.paned
        onLoaded: root.notesLaneItem?.centreOnCaret()
        sourceComponent: Item {
            // The guide, a step at a time.
            Loader {
                id: rollTour

                objectName: "rollTourLoader"
                y: root.paneTop
                width: parent.width
                height: active ? implicitHeight : 0
                active: root.tourOpen && root.rollShown && !root.rollMini && root.notesLaneItem !== null

                sourceComponent: RollTour {
                    objectName: "rollTour"
                    width: rollTour.width
                    document: root.document
                    roll: rollState
                    lane: root.notesLaneItem
                    looping: root.looping
                    folds: rollState.slim.join() + root.scoreFolded
                    zoom: timeAxis.pixelsPerSecond + "/" + (root.notesLaneItem?.rowHeight ?? 0)
                    shownLanes: root.lanes?.shownLanes.join() ?? ""
                    onCloseRequested: root.tourOpen = false
                }
            }
            // What notes are written with, and what is done to those selected.
            Loader {
                id: rollStrip

                property bool kept: false

                y: rollTour.y + rollTour.height
                width: parent.width
                height: root.rollMini ? 0 : implicitHeight
                active: (root.rollShown && !root.rollMini && root.notesLaneItem !== null) || kept
                visible: !root.rollMini
                onLoaded: kept = true

                sourceComponent: RollStrip {
                    objectName: "rollStrip"
                    width: rollStrip.width
                    document: root.document
                    lane: root.notesLaneItem
                    editor: instrumentEditor
                    roll: rollState
                    gridDen: root.notesGridDen
                    folded: root.notesFolded
                    playedMode: root.lanes?.playedMode ?? false
                    onGridChosen: denominator => root.notesGridDen = denominator
                    onFoldToggled: root.notesFolded = !root.notesFolded
                }
            }

            // The ruler: the sections, the measures with their chords, and for a
            // fretted instrument the hand and its technique (ADR-0487).
            Rectangle {
                id: rulerRow

                y: rollStrip.y + rollStrip.height
                width: parent.width
                height: root.rollMini ? 0 : ruler.wantedHeight
                clip: root.timeWidth > root.timeRoom
                color: Theme.surface
                visible: !root.rollMini

                RollHead {
                    objectName: "rollFoldKeys"
                    width: root.rollHead
                    height: ruler.measuresHeight
                    glyph: root.notesLaneItem?.percussion ? Icons.drumPieces
                         : root.notesLaneItem?.stringRows ? Icons.strings : Icons.keyboardKeys
                    text: root.notesLaneItem?.percussion ? qsTr("Drums")
                        : root.notesLaneItem?.stringRows ? qsTr("Strings") : qsTr("Keyboard")
                    sideways: true
                    folded: rollState.isSlim("keys")
                    thin: root.rollHead < Theme.laneHeader
                    onClicked: rollState.fold("keys", !folded)
                }
                Repeater {
                    // Folded, the two rows share one.
                    model: !(ruler.wantedHeight > ruler.measuresHeight) ? []
                         : ruler.slim ? ["guide"]
                         : ["hand", "technique"].filter(row => rollState[row])

                    delegate: RollHead {
                        required property string modelData
                        required property int index

                        objectName: "rollFold_" + modelData
                        y: ruler.measuresHeight + index * height
                        width: root.rollHead
                        height: ruler.slim ? ruler.wantedHeight - ruler.measuresHeight : Theme.scaled(20)
                        glyph: modelData === "technique" ? Icons.strokes : Icons.handPosition
                        text: modelData === "technique" ? qsTr("Technique") : qsTr("Hand")
                        folded: ruler.slim
                        thin: root.rollHead < Theme.laneHeader
                        onClicked: rollState.fold("guide", !rollState.isSlim("guide"))
                    }
                }
                // A click moves playback there, a drag marks what repeats; the wheel
                // scrolls, with Ctrl zooms. From the keyboard the song string and the
                // transport's keys move playback (ADR-0235).
                RollGuideView {
                    id: ruler

                    objectName: "lowerRuler"
                    x: root.rollHead
                    width: root.timeWidth
                    height: parent.height
                    axis: timeAxis
                    document: root.document
                    showSections: rollState.sections
                    showChords: rollState.chords
                    showHand: root.fretAids && rollState.hand
                    showTechnique: root.fretAids && rollState.technique
                    slim: rollState.isSlim("guide") || root.height < Theme.scaled(380)
                    loopFrom: root.loopFrom * root.cursorSpeed
                    loopTo: root.loopTo * root.cursorSpeed
                    looping: root.looping
                    surface: Theme.surface
                    bar: Theme.bar
                    line: Theme.line
                    ink: Theme.ink
                    inkSoft: Theme.inkSoft
                    accent: Theme.accentInk
                    wash: Theme.accentWash
                    warning: Theme.warning
                    font.pixelSize: Theme.fontCaption
                    onSeekRequested: seconds => root.seekRequested(seconds / root.cursorSpeed)
                    onLoopRequested: (from, to) => root.loopRequested(from / root.cursorSpeed,
                                                                      to / root.cursorSpeed)
                }
                TimeCut {
                    color: rulerRow.color
                }
                MouseArea { // the wheel both ways, with any key
                    anchors.fill: parent
                    z: -1
                    acceptedButtons: Qt.NoButton
                    onWheel: event => root.wheel(event)
                }
                Rectangle {
                    x: root.rollHead - 1
                    width: 1
                    height: parent.height
                    color: Theme.line
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: Theme.line
                }
            }

            // Strip of folded lanes that hold automation points, shown on demand.
            Rectangle {
                id: foldedStrip

                objectName: "foldedAutomationStrip"
                readonly property bool shown: !root.rollMini && root.lanes !== null
                                              && root.lanes.hasHiddenWithPoints

                y: rulerRow.y + rulerRow.height
                width: parent.width
                height: shown ? 28 : 0
                visible: shown
                clip: true
                color: Theme.bar

                Item {
                    anchors.fill: parent
                    anchors.leftMargin: root.rollHead
                    anchors.rightMargin: 8

                    PlainLabel {
                        id: foldedHeading

                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Folded automation:")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                    }
                    Flickable {
                        id: foldedChips

                        anchors.left: foldedHeading.right
                        anchors.leftMargin: 6
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        height: contentWidth > width ? 26 : 22 // its bar under the chips
                        contentWidth: foldedChipRow.width
                        boundsBehavior: Flickable.StopAtBounds
                        clip: true
                        ScrollBar.horizontal: Scroll {
                            implicitHeight: 3
                            padding: 0
                        }

                        SidewaysWheel { view: foldedChips }

                        Row {
                            id: foldedChipRow

                            spacing: 6

                            Repeater {
                                model: foldedStrip.shown ? root.lanes.foldedLanesWithPoints : []

                                delegate: Chip {
                                    required property var modelData

                                    objectName: "foldedLaneChip_" + modelData.lane
                                    implicitHeight: 22
                                    on: true
                                    text: modelData.name
                                    tip: qsTr("Open %1 lane").arg(modelData.name)
                                    Accessible.role: Accessible.Button
                                    onClicked: root.lanes.show(modelData.lane, true)
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: Theme.line
                }
            }

            // The lanes, under one grid of the measures and beats.
            Item {
                id: laneArea

                // How tall each lane is: the notes take what the others leave, and
                // where that is too little the others fold, the one last opened last.
                readonly property var plan: {
                    const others = [];
                    let taken = 0;
                    let least = 0;
                    const count = laneRepeater.made;
                    for (let at = 0; at < count; ++at) {
                        const row = laneRepeater.itemAt(at);
                        if (!row || !row.shown)
                            continue;
                        if (row.kind === "notes") {
                            least = root.notesLaneItem?.stringRows ? Theme.scaled(19) * root.notesLaneItem.stringCount
                                                                   : Theme.scaled(116);
                            continue;
                        }
                        const tall = rollState.isSlim(row.lane) ? root.slimLane : Math.max(row.size, Theme.scaled(52));
                        others.push({ lane: row.lane, height: tall });
                        taken += tall;
                    }
                    if (least > 0) {
                        others.sort((a, b) => (b.lane === root.lastLane) - (a.lane === root.lastLane));
                        for (let at = others.length - 1; at >= 0 && height - taken < least; --at) {
                            taken -= others[at].height - root.slimLane;
                            others[at].height = root.slimLane;
                        }
                    }
                    const heights = {};
                    for (const each of others)
                        heights[each.lane] = each.height;
                    heights.notes = Math.max(least, height - taken);
                    return heights;
                }

                y: foldedStrip.y + foldedStrip.height
                width: parent.width
                height: Math.max(0, mapRow.y - y)
                visible: !root.rollMini
                clip: root.timeWidth > root.timeRoom

                TimeGrid {
                    objectName: "lowerGrid"
                    x: root.rollHead
                    width: root.timeWidth
                    height: Math.min(parent.height, lanesView.contentHeight)
                    axis: timeAxis
                    measureLine: Theme.line
                    beatLine: Qt.alpha(Theme.line, 0.45)
                }

                Flickable {
                    id: lanesView

                    objectName: "lowerLanes"
                    anchors.fill: parent
                    contentHeight: laneColumn.height
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    ScrollBar.vertical: Scroll {}

                    // Ctrl and the wheel zoom; Shift and the wheel, or a sideways
                    // wheel, scroll the time. The wheel alone scrolls the lanes.
                    WheelHandler {
                        acceptedModifiers: Qt.ControlModifier
                        onWheel: event => root.wheel({
                            modifiers: Qt.ControlModifier,
                            angleDelta: event.angleDelta,
                            x: event.x
                        })
                    }
                    // With Shift too, or Alt alone, the rows of the notes.
                    WheelHandler {
                        acceptedModifiers: Qt.ControlModifier | Qt.ShiftModifier
                        onWheel: event => root.zoomRows(event)
                    }
                    WheelHandler {
                        acceptedModifiers: Qt.AltModifier
                        onWheel: event => root.zoomRows(event)
                    }
                    WheelHandler {
                        acceptedModifiers: Qt.ShiftModifier
                        onWheel: event => root.wheel({
                            modifiers: Qt.NoModifier,
                            angleDelta: Qt.point(event.angleDelta.y || event.angleDelta.x, 0),
                            x: event.x
                        })
                    }
                    WheelHandler {
                        orientation: Qt.Horizontal
                        acceptedModifiers: Qt.NoModifier
                        onWheel: event => root.wheel({
                            modifiers: Qt.NoModifier,
                            angleDelta: Qt.point(event.angleDelta.x, 0),
                            x: event.x
                        })
                    }

                    Column {
                        id: laneColumn

                        width: lanesView.width

                        Repeater {
                            id: laneRepeater

                            /// How many there are, once they are made.
                            property int made: 0

                            model: root.lanes
                            onItemAdded: made = count
                            onItemRemoved: made = count

                            delegate: Item {
                                id: laneRow

                                required property string lane
                                required property string name
                                required property string kind
                                required property bool shown
                                required property int size
                                required property bool hasPoints
                                required property int effectId
                                required property string effectParam
                                required property bool removable

                                /// What the lane has under the pointer.
                                readonly property string pointing: (dynamicsLoader.item as DynamicsLaneView)?.pointing ?? ""
                                /// Folded to a line: by hand, or for want of room.
                                readonly property bool slim: kind !== "notes" && height <= root.slimLane

                                objectName: "lane_" + lane
                                width: laneColumn.width
                                height: shown ? laneArea.plan[kind === "notes" ? "notes" : lane] ?? 0 : 0
                                visible: shown

                                HoverHandler {
                                    enabled: laneRow.kind !== "notes"
                                    onHoveredChanged: {
                                        if (hovered)
                                            root.pointedLane = laneRow;
                                        else if (root.pointedLane === laneRow)
                                            root.pointedLane = null;
                                    }
                                }

                                // The lane's icon and name, which fold it to a line or
                                // open it; the right button also hides it.
                                RollHead {
                                    id: laneNames

                                    objectName: "lowerFoldLane_" + laneRow.lane
                                    visible: laneRow.kind !== "notes"
                                    width: root.rollHead
                                    height: parent.height
                                    glyph: laneRow.lane === "hihat" ? Icons.hiHat
                                         : laneRow.kind === "dynamics" ? Icons.dynamics
                                         : laneRow.kind === "recording" ? Icons.recording
                                         : laneRow.kind === "effect" ? Icons.drive
                                         : laneRow.lane === "pan" ? Icons.pan : Icons.sound
                                    text: laneRow.name
                                    folded: laneRow.slim
                                    thin: root.rollHead < Theme.laneHeader
                                    onClicked: root.turnLane(laneRow.lane, laneRow.slim)
                                    onMenuRequested: laneHeadMenu.openFor(laneRow, laneNames)

                                    IconButton {
                                        id: hideButton

                                        objectName: "lowerHideLane_" + laneRow.lane
                                        visible: !laneNames.thin && !laneRow.slim
                                        opacity: laneNames.hovered || hovered || activeFocus ? 1 : 0
                                        anchors.right: parent.right
                                        anchors.rightMargin: 3
                                        y: 1
                                        implicitWidth: Theme.scaled(22)
                                        implicitHeight: Theme.scaled(22)
                                        padding: 4
                                        iconPath: laneRow.removable && laneRow.hasPoints
                                                  ? Icons.minus : Icons.close
                                        tip: laneRow.removable && !laneRow.hasPoints
                                             ? qsTr("Remove the %1 lane").arg(laneRow.name)
                                             : qsTr("Hide the %1 lane").arg(laneRow.name)
                                        onClicked: laneHeadMenu.hide(laneRow)
                                    }
                                    IconButton {
                                        id: recordingOptionsButton

                                        objectName: "recordingOptionsButton"
                                        visible: laneRow.kind === "recording" && !laneRow.slim
                                        anchors.left: parent.left
                                        anchors.leftMargin: 2
                                        y: Theme.scaled(24)
                                        implicitWidth: Theme.scaled(26)
                                        implicitHeight: Theme.scaled(24)
                                        padding: 4
                                        iconPath: Icons.gear
                                        checked: recordingOptions.opened
                                        tip: qsTr("Recording options")
                                        onClicked: {
                                            if (recordingOptions.opened)
                                                recordingOptions.close();
                                            else
                                                recordingOptions.openBy(recordingOptionsButton);
                                        }
                                    }
                                    PlainLabel {
                                        anchors.left: recordingOptionsButton.right
                                        anchors.leftMargin: 4
                                        anchors.right: parent.right
                                        anchors.rightMargin: 4
                                        anchors.verticalCenter: recordingOptionsButton.verticalCenter
                                        visible: recordingOptionsButton.visible && !laneNames.thin
                                                 && text.length > 0
                                        text: {
                                            const ctrl = root.recordingController;
                                            if (ctrl) {
                                                if (ctrl.loading)
                                                    return qsTr("Loading…");
                                                if (ctrl.error.length > 0)
                                                    return ctrl.error;
                                                if (ctrl.hasRecording)
                                                    return ctrl.recordingName;
                                            }
                                            return (recordingLoader.item !== null
                                                    && recordingLoader.item.hasRecording
                                                    && recordingLoader.item.recordingName.length > 0)
                                                   ? recordingLoader.item.recordingName : "";
                                        }
                                        elide: Text.ElideMiddle
                                        font.pixelSize: Theme.fontCaption
                                        color: root.recordingController
                                               && root.recordingController.error.length > 0
                                               ? Theme.dangerInk : Theme.inkSoft
                                    }
                                    Rectangle {
                                        anchors.right: parent.right
                                        width: 1
                                        height: parent.height
                                        color: Theme.line
                                    }
                                }
                                // The scale, each value's name at the height the drawing
                                // puts that value.
                                Item {
                                    x: parent.width - width
                                    z: 1
                                    width: root.rollGutter
                                    height: parent.height
                                    visible: !laneRow.slim && laneRow.kind !== "notes"

                                    Repeater {
                                        model: laneRow.kind === "dynamics" && dynamicsLoader.item
                                               ? dynamicsLoader.item.scaleYs(laneRow.height).map((y, at) => ({
                                                       y: y, text: (laneRow.lane === "hihat"
                                                                    ? [qsTr("open"), qsTr("half"), qsTr("shut")]
                                                                    : ["fff", "mf", "ppp"])[at] }))
                                               : mixLoader.item
                                                 ? [{ y: mixLoader.item.scalePad, text: mixLoader.item.maxLabel },
                                                    { y: laneRow.height - mixLoader.item.scalePad,
                                                      text: mixLoader.item.minLabel }] : []

                                        delegate: PlainLabel {
                                            required property var modelData

                                            x: 4
                                            width: parent.width - x
                                            y: Math.max(0, Math.min(laneRow.height - height,
                                                                    modelData.y - height / 2))
                                            text: modelData.text
                                            fontSizeMode: Text.HorizontalFit
                                            minimumPixelSize: 8
                                            elide: Text.ElideRight
                                            font.pixelSize: Theme.fontCaption
                                            font.italic: laneRow.lane === "dynamics"
                                            color: Theme.inkSoft
                                        }
                                    }
                                }
                                Loader {
                                    id: notesLoader

                                    width: parent.width
                                    height: parent.height
                                    active: laneRow.shown && laneRow.kind === "notes"

                                    sourceComponent: Item {
                                        readonly property bool percussion: notesView.percussion

                                        WheelHandler {
                                            orientation: Qt.Vertical
                                            acceptedModifiers: Qt.NoModifier
                                            onWheel: event => {
                                                if (notesView.maxScrollY > 0) {
                                                    notesView.scrollVerticalBy(-event.angleDelta.y / 120
                                                                               * notesView.rowHeight * 3);
                                                    event.accepted = true;
                                                } else {
                                                    event.accepted = false;
                                                }
                                            }
                                        }

                                        PitchHeaderView {
                                            id: pitchHeader

                                            objectName: "pitchHeader"
                                            width: root.rollHead
                                            height: parent.height
                                            beat: Theme.beatInk
                                            Component.onCompleted: root.notesHeadItem = pitchHeader
                                            Component.onDestruction: {
                                                if (root.notesHeadItem === pitchHeader)
                                                    root.notesHeadItem = null;
                                            }
                                            onAuditionRequested: (midi, drum) => root.noteAuditionRequested(midi, drum)
                                            notesLane: notesView
                                            surface: Theme.surface
                                            lineColour: Theme.line
                                            ink: Theme.ink
                                            inkSoft: Theme.inkSoft
                                            keyShade: Theme.accentWash
                                            accent: Theme.accentInk
                                            font.pixelSize: Theme.fontCaption

                                            WheelHandler {
                                                acceptedModifiers: Qt.ControlModifier
                                                onWheel: event => root.zoomRows(event)
                                            }
                                        }

                                        NotesLaneView {
                                            id: notesView

                                            objectName: "notesLane"
                                            x: root.rollHead
                                            width: root.timeWidth
                                            room: root.timeRoom
                                            height: parent.height
                                            axis: timeAxis
                                            document: root.document
                                            twin: tabLoader.item as NotesLaneView
                                            folded: root.notesFolded
                                            drumKeys: root.drumKeys
                                            gridDenominator: root.notesGridDen
                                            dimInactiveVoices: root.dimInactiveVoices
                                            clickWrites: root.mouseWriting
                                            playedMode: root.lanes ? root.lanes.playedMode : false
                                            guitar: rollState.guitar
                                            byStrings: rollState.strings
                                            showLines: rollState.lines
                                            showNames: rollState.names
                                            showOthers: rollState.others
                                            colourByString: rollState.byString
                                            guide: ruler
                                            running: root.playing
                                            stringHues: Theme.stringHues
                                            beat: Theme.beatInk
                                            warning: Theme.warning
                                            trackHues: Theme.trackHues
                                            surface: Theme.surface
                                            lineColour: Theme.line
                                            ink: Theme.ink
                                            accent: Theme.accentInk
                                            keyShade: Theme.accentWash
                                            font.pixelSize: Theme.fontCaption
                                            activeFocusOnTab: true
                                            Accessible.role: Accessible.Pane
                                            Accessible.name: laneRow.name
                                            FocusRing {}
                                            Component.onCompleted: root.notesLaneItem = notesView
                                            Component.onDestruction: {
                                                if (root.notesLaneItem === notesView)
                                                    root.notesLaneItem = null;
                                            }
                                            onContextMenuRequested: (x, y, onNote, fretted, canAddHere) => {
                                                root.openNotesMenu(notesView, x, y, onNote, fretted, canAddHere);
                                            }
                                        }

                                        LitNotesView {
                                            anchors.fill: notesView
                                            lane: notesView
                                        }
                                        // How many notes lie over and under the rows
                                        // shown, and the rows' scroll bar between them.
                                        Item {
                                            anchors.right: parent.right
                                            width: root.rollGutter
                                            height: parent.height

                                            TimeCut {}

                                            component Hidden: AbstractButton {
                                                id: hidden

                                                required property bool above
                                                readonly property int notes: above ? notesView.hiddenAbove
                                                                                   : notesView.hiddenBelow

                                                objectName: above ? "rollHiddenAbove" : "rollHiddenBelow"
                                                visible: notes > 0
                                                x: 2
                                                y: above ? 3 : parent.height - height - 3
                                                width: parent.width - 4
                                                height: Theme.scaled(18)
                                                focusPolicy: Qt.TabFocus
                                                hoverEnabled: true
                                                Accessible.name: above ? qsTr("%n note(s) above", "", notes)
                                                                       : qsTr("%n note(s) below", "", notes)
                                                onClicked: notesView.showHidden(above)

                                                HoverHandler {
                                                    cursorShape: Qt.PointingHandCursor
                                                }
                                                background: Rectangle {
                                                    radius: height / 2
                                                    color: hidden.pressed ? Theme.pressed
                                                         : hidden.hovered ? Theme.accentWash : Theme.bar
                                                    border.width: hidden.visualFocus ? 2 : 1
                                                    border.color: hidden.visualFocus || hidden.hovered
                                                                  ? Theme.accentInk : Theme.line
                                                }
                                                contentItem: PlainLabel {
                                                    text: (hidden.above ? "▲" : "▼") + Math.min(99, hidden.notes)
                                                    horizontalAlignment: Text.AlignHCenter
                                                    verticalAlignment: Text.AlignVCenter
                                                    font.pixelSize: Theme.fontCaption
                                                    color: hidden.hovered ? Theme.accentInk : Theme.inkSoft
                                                }
                                                ToolTip.visible: hovered
                                                ToolTip.delay: Theme.tipDelay
                                                ToolTip.text: Accessible.name
                                            }

                                            Hidden {
                                                above: true
                                            }
                                            Hidden {
                                                above: false
                                            }
                                            Scroll {
                                                id: notesScroll

                                                anchors.top: parent.top
                                                anchors.bottom: parent.bottom
                                                anchors.topMargin: Theme.scaled(24)
                                                anchors.bottomMargin: Theme.scaled(24)
                                                anchors.horizontalCenter: parent.horizontalCenter
                                                orientation: Qt.Vertical
                                                visible: notesView.maxScrollY > 0 && height > Theme.scaled(30)
                                                size: notesView.contentHeight > 0
                                                      ? Math.min(1, notesView.height / notesView.contentHeight)
                                                      : 1
                                                Binding on position {
                                                    when: !notesScroll.pressed
                                                    value: notesView.contentHeight > 0
                                                           ? notesView.scrollY / notesView.contentHeight : 0
                                                }
                                                onPositionChanged: {
                                                    if (pressed)
                                                        notesView.scrollRowsTo(position);
                                                }
                                            }
                                        }
                                    }
                                }
                                Loader {
                                    id: dynamicsLoader

                                    x: root.rollHead
                                    width: root.timeWidth
                                    height: parent.height
                                    active: laneRow.shown && laneRow.kind === "dynamics"

                                    sourceComponent: DynamicsLaneView {
                                        id: dynamicsView

                                        objectName: laneRow.lane + "Lane"
                                        hatOpenings: laneRow.lane === "hihat"
                                        axis: timeAxis
                                        document: root.document
                                        hue: Theme.trackHue(root.document ? root.document.caretTrack : 0)
                                        stringHues: root.fretAids ? Theme.stringHues : []
                                        surface: Theme.surface
                                        lineColour: Theme.line
                                        ink: Theme.ink
                                        inkSoft: Theme.inkSoft
                                        accent: Theme.accentInk
                                        font.pixelSize: Theme.fontCaption
                                        activeFocusOnTab: true
                                        Accessible.role: Accessible.Pane
                                        Accessible.name: laneRow.name
                                        FocusRing {}
                                        onContextMenuRequested: (x, y, hasTarget, currentDynamic,
                                                                 currentHairpin, onWedge,
                                                                 hasCustomVelocity) => {
                                            if (hatOpenings) {
                                                const hat = hatMenu.made();
                                                hat.lane = dynamicsView;
                                                hat.told = hasCustomVelocity;
                                                hat.goes = dynamicsView.contextHatEnd();
                                                hat.popup(dynamicsView, x, y);
                                                return;
                                            }
                                            const menu = dynamicsMenu.made();
                                            menu.targetLane = dynamicsView;
                                            menu.hasTarget = hasTarget;
                                            menu.currentDynamic = currentDynamic;
                                            menu.currentHairpin = currentHairpin;
                                            menu.onWedge = onWedge;
                                            menu.hasCustomVelocity = hasCustomVelocity;
                                            menu.popup(dynamicsView, x, y);
                                        }
                                    }
                                }
                                Loader {
                                    id: mixLoader

                                    x: root.rollHead
                                    width: root.timeWidth
                                    height: parent.height
                                    active: laneRow.shown
                                            && (laneRow.kind === "mix" || laneRow.kind === "effect")

                                    sourceComponent: MixLaneView {
                                        id: mixView

                                        objectName: "mixLane_" + laneRow.lane
                                        axis: timeAxis
                                        document: root.document
                                        parameter: laneRow.kind === "effect" ? laneRow.effectParam
                                                                             : laneRow.lane
                                        effectId: laneRow.effectId
                                        hue: Theme.trackHue(root.document ? root.document.caretTrack : 0)
                                        surface: Theme.surface
                                        lineColour: Theme.line
                                        ink: Theme.ink
                                        font.pixelSize: Theme.fontCaption
                                        activeFocusOnTab: true
                                        Accessible.role: Accessible.Pane
                                        Accessible.name: laneRow.name
                                        FocusRing {}
                                        onContextMenuRequested: (x, y, onPoint, gradual) => {
                                            const menu = mixMenu.made();
                                            menu.targetLane = mixView;
                                            menu.onPoint = onPoint;
                                            menu.gradual = gradual;
                                            menu.popup(mixView, x, y);
                                        }
                                    }
                                }
                                Loader {
                                    id: recordingLoader

                                    x: root.rollHead
                                    width: root.timeWidth
                                    height: parent.height
                                    active: laneRow.shown && laneRow.kind === "recording"

                                    sourceComponent: RecordingLaneView {
                                        id: recordingView

                                        objectName: "recordingLane"
                                        axis: timeAxis
                                        document: root.document
                                        waveColour: Theme.accent
                                        markerColour: Theme.inkSoft
                                        pinnedMarkerColour: Theme.accentInk
                                        attackColour: Theme.warning
                                        surface: Theme.surface
                                        lineColour: Theme.line
                                        ink: Theme.ink
                                        font.pixelSize: Theme.fontCaption
                                        activeFocusOnTab: true
                                        Accessible.role: Accessible.Pane
                                        Accessible.name: laneRow.name
                                        FocusRing {}
                                        Component.onCompleted: root.recordingLaneItem = recordingView
                                        Component.onDestruction: {
                                            if (root.recordingLaneItem === recordingView)
                                                root.recordingLaneItem = null;
                                        }
                                        onContextMenuRequested: (x, y, hasRecording, measure, pinned,
                                                                 recordingSeconds, occurrence) => {
                                            const menu = recordingMenu.made();
                                            menu.targetLane = recordingView;
                                            menu.hasRecording = hasRecording;
                                            menu.measure = measure;
                                            menu.occurrence = occurrence;
                                            menu.pinned = pinned;
                                            menu.recordingSeconds = recordingSeconds;
                                            menu.popup(recordingView, x, y);
                                        }
                                    }
                                }
                                TimeCut {
                                    visible: laneRow.kind !== "notes" && root.timeWidth > root.timeRoom
                                }
                                // A folded lane is looked at, not edited: a click opens it.
                                MouseArea {
                                    Accessible.ignored: true
                                    x: root.rollHead
                                    width: root.timeRoom
                                    height: parent.height
                                    visible: laneRow.slim
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: laneNames.clicked()
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width
                                    height: 1
                                    color: Theme.line
                                }
                                // The upper edge, dragged to make the lane taller, or so
                                // low that it folds; with the keyboard on it, Up and
                                // Down do.
                                Item {
                                    id: laneEdge

                                    function give(tall) {
                                        root.lastLane = laneRow.lane;
                                        rollState.fold(laneRow.lane, tall < Theme.scaled(38));
                                        if (tall >= Theme.scaled(38))
                                            root.lanes.resize(laneRow.lane, Math.round(
                                                                  Math.max(Theme.scaled(52), tall)));
                                    }

                                    y: -3
                                    width: parent.width
                                    height: 6
                                    z: 1
                                    visible: laneRow.kind !== "notes"
                                    activeFocusOnTab: true
                                    Accessible.role: Accessible.Slider
                                    Accessible.name: qsTr("Height of the %1 lane").arg(laneRow.name)
                                    Keys.onUpPressed: give(Math.max(laneRow.height, Theme.scaled(44)) + 8)
                                    Keys.onDownPressed: give(laneRow.height - 8)

                                    Rectangle {
                                        y: 2
                                        width: parent.width
                                        height: 2
                                        color: Theme.accentInk
                                        visible: laneEdge.activeFocus || edgeArea.containsMouse
                                                 || edgeArea.pressed
                                    }
                                    MouseArea {
                                        id: edgeArea

                                        property real pressedAt: 0
                                        property real sizeAtPress: 0

                                        Accessible.ignored: true
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.SizeVerCursor
                                        preventStealing: true
                                        onPressed: mouse => {
                                            pressedAt = mapToItem(null, mouse.x, mouse.y).y;
                                            sizeAtPress = laneRow.height;
                                        }
                                        onPositionChanged: mouse => {
                                            if (!pressed)
                                                return;
                                            const by = pressedAt - mapToItem(null, mouse.x, mouse.y).y;
                                            if (Math.abs(by) > 2)
                                                laneEdge.give(sizeAtPress + by);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // What does not repeat stands back while a passage does.
                Repeater {
                    model: root.looping && root.loopTo > root.loopFrom ? 2 : 0

                    delegate: Rectangle {
                        required property int index
                        readonly property real edge: Math.max(0, Math.min(root.timeRoom, (
                            (index === 0 ? root.loopFrom : root.loopTo) * root.cursorSpeed - timeAxis.start)
                            * timeAxis.pixelsPerSecond))

                        x: root.rollHead + (index === 0 ? 0 : edge)
                        width: index === 0 ? edge : root.timeRoom - edge
                        height: parent.height
                        color: Qt.alpha(Theme.desk, 0.45)
                    }
                }

                Label {
                    anchors.centerIn: parent
                    visible: root.lanes && root.lanes.shownLanes.length === 0
                    text: qsTr("No lane is shown: choose some under Lanes.")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
            }

            // The whole song in little: what of it the panel shows, dragged to move.
            Item {
                id: mapRow

                readonly property bool slim: rollState.isSlim("map") && !root.rollMini

                width: parent.width
                height: root.rollMini ? Math.max(0, root.height - root.paneTop) : slim ? root.slimLane : Theme.scaled(48)
                y: root.height - rollHint.height - height

                RollHead {
                    objectName: "rollFoldMap"
                    width: root.rollHead
                    height: parent.height
                    glyph: Icons.songMap
                    text: qsTr("Song")
                    folded: mapRow.slim
                    thin: root.rollHead < Theme.laneHeader
                    enabled: !root.rollMini
                    onClicked: rollState.fold("map", !mapRow.slim)
                }
                SongMap {
                    objectName: "songMap"
                    x: root.rollHead
                    width: root.timeRoom
                    height: parent.height
                    axis: timeAxis
                    document: root.document
                    slim: mapRow.slim
                    showSections: rollState.sections
                    stringHues: root.fretAids && rollState.byString ? Theme.stringHues : []
                    alone: root.rollMini
                    loopFrom: root.loopFrom * root.cursorSpeed
                    loopTo: root.loopTo * root.cursorSpeed
                    onSeekRequested: seconds => root.seekRequested(seconds / root.cursorSpeed)
                }
            }
            Loader {
                id: rollHint

                readonly property bool fits: root.restHeight >= Theme.scaled(330)
                property bool kept: false

                anchors.bottom: parent.bottom
                width: parent.width
                height: fits ? Theme.scaled(26) : 0
                active: (root.rollShown && fits) || kept
                visible: fits
                onLoaded: kept = true

                sourceComponent: RollHint {
                    objectName: "rollHint"
                    width: rollHint.width
                    lane: root.notesLaneItem
                    keys: root.notesHeadItem
                    guide: ruler
                    document: root.document
                    tour: root.tourOpen
                    said: root.pointedLane ? rollHint.ofLane(root.pointedLane) : null
                    onTourToggled: root.tourOpen = !root.tourOpen
                }

                // What the lanes under the notes do.
                function ofLane(row): var {
                    if (row.slim)
                        return { title: row.name, does: [["click", qsTr("its name opens it")]] };
                    if (row.kind === "recording")
                        return { title: row.name, does: [["right", qsTr("more options")]] };
                    if (row.lane === "hihat")
                        return { title: row.name, does: row.pointing === "stalk"
                                 ? [["drag", qsTr("up or down: how far open")], ["click", qsTr("select the note")]]
                                 : [["drag", qsTr("draw the opening of several hi-hats")]] };
                    if (row.kind !== "dynamics")
                        return { title: row.name, does: [["click", qsTr("put a point")], ["drag", qsTr("move the point")],
                                                         ["right", qsTr("more options")]] };
                    switch (row.pointing) {
                    case "stalk":
                        return { title: row.name, does: [["drag", qsTr("up or down: how loud")],
                                                         ["click", qsTr("select the note")]] };
                    case "mark":
                        return { title: row.name, does: [["click", qsTr("change the mark")]] };
                    case "wedge":
                        return { title: row.name, does: [["click", qsTr("turn it round or take it away")]] };
                    }
                    return { title: row.name, does: [["drag", qsTr("draw a crescendo or a diminuendo: the score gets it too")],
                                                     ["right", qsTr("more options")]] };
                }
            }

            // Folds a lane, opens it, or takes it from the panel.
            LaterMenu {
                id: laneHeadMenu

                function openFor(lane, item) {
                    made().row = lane;
                    popup(item, 0, Theme.scaled(22));
                }
                function hide(lane) {
                    if (lane.removable && !lane.hasPoints)
                        root.lanes.removeEffectLane(lane.lane);
                    else
                        root.lanes.show(lane.lane, false);
                }

                sourceComponent: AppMenu {
                    id: laneActions

                    property var row: null

                    AppMenuItem {
                        text: laneActions.row?.slim ? qsTr("Open") : qsTr("Fold to a line")
                        onTriggered: root.turnLane(laneActions.row.lane, laneActions.row.slim)
                    }
                    AppMenuItem {
                        text: qsTr("Hide")
                        iconPath: Icons.close
                        onTriggered: laneHeadMenu.hide(laneActions.row)
                    }
                }
            }

            // Where playback stands, over the ruler and the lanes.
            Rectangle {
                objectName: "lowerCursor"
                visible: !root.rollMini && timeAxis.cursorShown
                x: root.rollHead + timeAxis.cursorX - 1
                y: rulerRow.y
                width: 2
                height: laneArea.y + laneArea.height - y
                color: Theme.beatInk
            }

            LaterMenu {
                id: mixMenu

                sourceComponent: AppMenu {
                    id: mixContextMenu

                    previewTitle: root.effectsTrackName
                    previewDetail: onPoint && gradual ? qsTr("Gradual") : ""
                    previewIcon: Icons.tuning

                    property var targetLane: null
                    property bool onPoint: false
                    property bool gradual: false

                    AppMenuItem {
                        text: qsTr("Gradual")
                        previewTitle: chosen ? qsTr("Off") : text
                        previewDetail: root.effectsTrackName
                        shown: mixContextMenu.onPoint && (mixContextMenu.targetLane?.canGlide ?? true)
                        chosen: mixContextMenu.gradual
                        onTriggered: {
                            if (mixContextMenu.targetLane)
                                mixContextMenu.targetLane.toggleContextGradual();
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Remove point")
                        previewTitle: root.effectsTrackName
                        previewDetail: text
                        previewIcon: Icons.trash
                        shown: mixContextMenu.onPoint
                        onTriggered: {
                            if (mixContextMenu.targetLane)
                                mixContextMenu.targetLane.removeContextPoint();
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Add point here")
                        shown: !mixContextMenu.onPoint
                        onTriggered: {
                            if (mixContextMenu.targetLane)
                                mixContextMenu.targetLane.addContextPoint();
                        }
                    }
                }
            }

            LaterMenu {
                id: hatMenu

                sourceComponent: AppMenu {
                    id: hatContextMenu

                    property DynamicsLaneView lane: null
                    /// The hi-hat under the menu says how far open it is.
                    property bool told: false
                    /// Where its pedal goes while it rings (ADR-0511), -1 when it stays.
                    property int goes: -1

                    previewTitle: root.effectsTrackName
                    previewIcon: Icons.hiHat

                    AppMenuItem {
                        text: qsTr("As open as its sign says")
                        enabled: hatContextMenu.told
                        onTriggered: hatContextMenu.lane?.applyContextResetVelocity()
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        text: qsTr("The pedal stays while it rings")
                        chosen: hatContextMenu.goes < 0
                        onTriggered: hatContextMenu.lane?.applyContextHatEnd(-1)
                    }
                    AppMenuItem {
                        text: qsTr("It closes while it rings")
                        chosen: hatContextMenu.goes >= 64
                        onTriggered: hatContextMenu.lane?.applyContextHatEnd(127)
                    }
                    AppMenuItem {
                        text: qsTr("It opens while it rings")
                        chosen: hatContextMenu.goes >= 0 && hatContextMenu.goes < 64
                        onTriggered: hatContextMenu.lane?.applyContextHatEnd(0)
                    }
                }
            }

            LaterMenu {
                id: dynamicsMenu

                sourceComponent: AppMenu {
                    id: dynamicsContextMenu

                    property var note: ({})
                    onAboutToShow: note = root.document ? root.document.selectedNotePreview() : ({})
                    readonly property var marks: ["ppp", "pp", "p", "mp", "mf", "f", "ff", "fff"]
                    previewTitle: hasTarget ? marks[currentDynamic] ?? "" : root.effectsTrackName
                    previewDetail: note.pitch ? note.pitch + " · " + velocityLabel(note.velocity) : ""
                    previewIcon: Icons.sound

                    function velocityLabel(amount: real): string {
                        return qsTr("Velocity %1").arg(Math.max(1, Math.min(127, Math.round(amount))));
                    }

                    property var targetLane: null
                    property bool hasTarget: false
                    property int currentDynamic: 4
                    property int currentHairpin: 0
                    property bool onWedge: false
                    property bool hasCustomVelocity: false
                    readonly property bool canTransformVelocity: root.document
                        ? (hasTarget
                           || root.document.hasRollSelection
                           || root.document.hasSelection
                           || root.document.caretPage >= 0)
                        : false

                    AppMenu {
                        id: dynamicSubmenu
                        previewChoices: true
                        previewIcon: Icons.sound

                        title: qsTr("Dynamic")
                        enabled: dynamicsContextMenu.hasTarget

                        MenuRows {
                            menu: dynamicSubmenu
                            model: dynamicsContextMenu.marks

                            delegate: AppMenuItem {
                                required property int index
                                required property string modelData

                                text: modelData
                                previewTitle: modelData
                                previewDetail: dynamicsContextMenu.previewTitle
                                chosen: dynamicsContextMenu.hasTarget
                                        && dynamicsContextMenu.currentDynamic === index
                                enabled: dynamicsContextMenu.hasTarget
                                onTriggered: {
                                    if (dynamicsContextMenu.targetLane)
                                        dynamicsContextMenu.targetLane.applyContextDynamic(index);
                                }
                            }
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        text: qsTr("Crescendo")
                        previewTitle: dynamicsContextMenu.previewTitle
                        previewDetail: text
                        previewIcon: Icons.crescendo
                        chosen: dynamicsContextMenu.hasTarget && dynamicsContextMenu.currentHairpin === 1
                        enabled: dynamicsContextMenu.hasTarget
                        onTriggered: {
                            if (dynamicsContextMenu.targetLane)
                                dynamicsContextMenu.targetLane.applyContextHairpin(1);
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Diminuendo")
                        previewTitle: dynamicsContextMenu.previewTitle
                        previewDetail: text
                        previewIcon: Icons.diminuendo
                        chosen: dynamicsContextMenu.hasTarget && dynamicsContextMenu.currentHairpin === 2
                        enabled: dynamicsContextMenu.hasTarget
                        onTriggered: {
                            if (dynamicsContextMenu.targetLane)
                                dynamicsContextMenu.targetLane.applyContextHairpin(2);
                        }
                    }
                    AppMenuItem {
                        text: qsTr("No hairpin")
                        previewTitle: dynamicsContextMenu.previewTitle
                        previewDetail: text
                        previewIcon: Icons.sound
                        chosen: dynamicsContextMenu.hasTarget && dynamicsContextMenu.currentHairpin === 0
                        enabled: dynamicsContextMenu.hasTarget
                        onTriggered: {
                            if (dynamicsContextMenu.targetLane)
                                dynamicsContextMenu.targetLane.applyContextHairpin(0);
                        }
                    }
                    AppMenuSeparator {}
                    AppMenu {
                        id: scaleVelocitiesSubmenu
                        previewTitle: dynamicsContextMenu.previewDetail || title
                        previewIcon: Icons.sound

                        title: qsTr("Scale velocities")
                        enabled: dynamicsContextMenu.canTransformVelocity

                        MenuRows {
                            menu: scaleVelocitiesSubmenu
                            model: [75, 90, 110, 125]

                            delegate: AppMenuItem {
                                required property int modelData

                                text: qsTr("%1%").arg(modelData)
                                previewTitle: dynamicsContextMenu.note.pitch
                                              ? dynamicsContextMenu.velocityLabel(dynamicsContextMenu.note.velocity
                                                                                   * modelData / 100)
                                              : text
                                previewDetail: dynamicsContextMenu.previewDetail
                                enabled: dynamicsContextMenu.canTransformVelocity
                                onTriggered: {
                                    if (root.document)
                                        root.document.scaleSelectedVelocities(modelData);
                                }
                            }
                        }
                    }
                    AppMenu {
                        id: offsetVelocitiesSubmenu
                        previewTitle: dynamicsContextMenu.previewDetail || title
                        previewIcon: Icons.sound

                        title: qsTr("Offset velocities")
                        enabled: dynamicsContextMenu.canTransformVelocity

                        MenuRows {
                            menu: offsetVelocitiesSubmenu
                            model: [-15, -5, 5, 15]

                            delegate: AppMenuItem {
                                required property int modelData

                                text: modelData > 0 ? "+" + modelData : String(modelData)
                                previewTitle: dynamicsContextMenu.note.pitch
                                              ? dynamicsContextMenu.velocityLabel(dynamicsContextMenu.note.velocity
                                                                                   + modelData)
                                              : text
                                previewDetail: dynamicsContextMenu.previewDetail
                                enabled: dynamicsContextMenu.canTransformVelocity
                                onTriggered: {
                                    if (root.document)
                                        root.document.offsetSelectedVelocities(modelData);
                                }
                            }
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Reset velocity to dynamics")
                        enabled: dynamicsContextMenu.hasCustomVelocity
                                 || (root.document ? root.document.hasCustomSelectedVelocity : false)
                        onTriggered: {
                            if (dynamicsContextMenu.targetLane)
                                dynamicsContextMenu.targetLane.applyContextResetVelocity();
                        }
                    }
                }
            }

            FileDialog {
                id: recordingFileDialog

                title: qsTr("Attach recording")
                fileMode: FileDialog.OpenFile
                nameFilters: [
                    qsTr("Audio files (*.wav *.flac *.mp3 *.ogg *.opus *.aiff *.aif)"),
                    qsTr("All files (*)")
                ]
                onAccepted: {
                    if (root.recordingController) {
                        root.recordingController.attachFile(selectedFile.toString(),
                                                            root.currentSongFolder(), true);
                    }
                }
            }

            LaterMenu {
                id: recordingOptions

                sourceComponent: Sheet {
                    id: recordingPopover

                    objectName: "recordingPopover"
                    x: (parent?.width ?? 0) + 6
                    y: Math.min(0, (parent?.height ?? 0) - height)
                    margins: 8
                    width: 280
                    focus: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                    contentItem: ColumnLayout {
                        spacing: 10

                        Label {
                            text: qsTr("Recording")
                            font.pixelSize: Theme.fontBody
                            font.weight: Font.DemiBold
                            color: Theme.ink
                        }

                        PlainLabel {
                            objectName: "recordingStatusLabel"
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            font.pixelSize: Theme.fontSmall
                            color: root.recordingController && root.recordingController.error.length > 0
                                   ? Theme.dangerInk
                                   : root.recordingController && root.recordingController.relocated
                                     ? Theme.accentInk : Theme.inkSoft
                            text: {
                                const ctrl = root.recordingController;
                                if (!ctrl)
                                    return qsTr("No recording attached");
                                if (ctrl.loading)
                                    return qsTr("Loading…");
                                if (ctrl.error.length > 0)
                                    return ctrl.error;
                                if (ctrl.hasRecording) {
                                    return ctrl.relocated
                                           ? qsTr("%1 (relocated)").arg(ctrl.recordingName)
                                           : ctrl.recordingName;
                                }
                                return qsTr("No recording attached");
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            RowLayout {
                                Layout.fillWidth: true

                                Label {
                                    text: qsTr("Volume")
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.inkSoft
                                }
                                Item {
                                    Layout.fillWidth: true
                                }
                                PlainLabel {
                                    text: qsTr("%1 %").arg(Math.round(recordingVolumeSlider.value * 100))
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.inkSoft
                                }
                            }

                            Fader {
                                id: recordingVolumeSlider

                                objectName: "recordingVolumeSlider"
                                Layout.fillWidth: true
                                from: 0.0
                                to: 2.0
                                stepSize: 0.01
                                enabled: root.recordingController !== null
                                tip: qsTr("Recording volume")
                                onMoved: {
                                    if (root.recordingController)
                                        root.recordingController.previewVolume(value);
                                }
                                onReleased: {
                                    if (root.recordingController)
                                        root.recordingController.setVolume(value);
                                }

                                Binding {
                                    target: recordingVolumeSlider
                                    property: "value"
                                    value: root.recordingController ? root.recordingController.volume : 0.8
                                    when: !recordingVolumeSlider.pressed
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            IconButton {
                                objectName: "recordingMutedChip"
                                iconPath: Icons.muteRecording
                                Accessible.role: Accessible.CheckBox
                                Accessible.checked: checked
                                checked: root.recordingController ? root.recordingController.muted : false
                                enabled: root.recordingController !== null
                                tip: qsTr("Mute recording")
                                onClicked: {
                                    if (root.recordingController)
                                        root.recordingController.setMuted(!root.recordingController.muted);
                                }
                            }

                            Item {
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Reference A4 (Hz)")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                            }

                            Stepper {
                                id: recordingTuningStepper

                                objectName: "recordingTuningStepper"
                                implicitWidth: 116
                                from: 415
                                to: 466
                                stepSize: 1
                                enabled: root.recordingController !== null
                                Accessible.name: qsTr("Reference A4 (Hz)")
                                textFromValue: (value, locale) => qsTr("%1 Hz").arg(value)
                                validator: RegularExpressionValidator {
                                    regularExpression: /[0-9]{0,3}\s*([Hh][Zz])?/
                                }
                                onValueModified: {
                                    if (root.recordingController)
                                        root.recordingController.setReferenceA4Hz(value);
                                }

                                Binding {
                                    target: recordingTuningStepper
                                    property: "value"
                                    value: root.recordingController
                                           ? Math.round(root.recordingController.referenceA4Hz) : 440
                                    when: !recordingTuningStepper.activeFocus
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            IconButton {
                                objectName: "recordingAttachButton"
                                tip: root.recordingController && root.recordingController.hasRecording
                                      ? qsTr("Replace…") : qsTr("Attach…")
                                iconPath: Icons.attachRecording
                                enabled: root.recordingController !== null
                                onClicked: {
                                    recordingPopover.close();
                                    recordingFileDialog.open();
                                }
                            }

                            IconButton {
                                objectName: "recordingClearButton"
                                danger: true
                                tip: qsTr("Clear recording")
                                iconPath: Icons.trash
                                enabled: root.recordingController !== null
                                         && (root.recordingController.hasRecording
                                             || root.recordingController.loading
                                             || root.recordingController.savedPath.length > 0
                                             || root.recordingController.error.length > 0)
                                onClicked: {
                                    if (root.recordingController)
                                        root.recordingController.clearRecording();
                                    recordingPopover.close();
                                }
                            }
                        }
                    }
                }
            }

            LaterMenu {
                id: recordingMenu

                sourceComponent: AppMenu {
                    id: recordingContextMenu

                    previewTitle: hasRecording ? root.recordingController?.recordingName ?? "" : qsTr("No recording attached")
                    previewDetail: hasRecording ? qsTr("%1 s").arg(recordingSeconds.toFixed(2)) : ""
                    previewIcon: Icons.sound

                    property var targetLane: null
                    property bool hasRecording: false
                    property int measure: -1
                    property int occurrence: 0
                    property bool pinned: false
                    property real recordingSeconds: 0

                    AppMenuItem {
                        text: recordingContextMenu.hasRecording
                              ? qsTr("Replace recording…") : qsTr("Attach recording…")
                        enabled: root.recordingController !== null
                        onTriggered: recordingFileDialog.open()
                    }
                    AppMenuItem {
                        text: qsTr("Clear recording")
                        previewTitle: qsTr("No recording attached")
                        previewDetail: recordingContextMenu.previewTitle
                        previewIcon: Icons.trash
                        shown: recordingContextMenu.hasRecording
                        enabled: root.recordingController !== null
                        onTriggered: {
                            if (root.recordingController)
                                root.recordingController.clearRecording();
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        text: qsTr("Set first downbeat here")
                        previewTitle: recordingContextMenu.previewDetail
                        previewDetail: recordingContextMenu.previewTitle
                        enabled: recordingContextMenu.hasRecording && root.recordingController !== null
                        onTriggered: {
                            if (root.recordingController)
                                root.recordingController.setFirstDownbeat(
                                    recordingContextMenu.recordingSeconds);
                        }
                    }
                    AppMenuItem {
                        text: recordingContextMenu.measure >= 0
                              ? qsTr("Pin measure %1 here").arg(recordingContextMenu.measure + 1)
                              : qsTr("Pin measure here")
                        enabled: recordingContextMenu.hasRecording
                                 && recordingContextMenu.measure >= 0
                                 && root.recordingController !== null
                        onTriggered: {
                            if (root.recordingController) {
                                root.recordingController.setSyncPoint(
                                    recordingContextMenu.measure, recordingContextMenu.recordingSeconds,
                                    recordingContextMenu.occurrence);
                            }
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Remove sync point at measure %1").arg(recordingContextMenu.measure + 1)
                        shown: recordingContextMenu.hasRecording
                               && recordingContextMenu.pinned
                               && recordingContextMenu.measure >= 0
                        enabled: root.recordingController !== null
                        onTriggered: {
                            if (root.recordingController)
                                root.recordingController.removeSyncPoint(recordingContextMenu.measure,
                                                                         recordingContextMenu.occurrence);
                        }
                    }
                    AppMenuSeparator {}
                    AppMenuItem {
                        text: qsTr("Snap to attacks")
                        chosen: recordingContextMenu.targetLane
                                ? recordingContextMenu.targetLane.snapToAttacks : true
                        enabled: recordingContextMenu.targetLane !== null
                        onTriggered: {
                            if (recordingContextMenu.targetLane)
                                recordingContextMenu.targetLane.snapToAttacks =
                                    !recordingContextMenu.targetLane.snapToAttacks;
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Muted")
                        previewTitle: recordingContextMenu.previewTitle
                        previewDetail: chosen ? qsTr("%1 %").arg(Math.round((root.recordingController?.volume ?? 0) * 100))
                                              : text
                        previewIcon: chosen ? Icons.sound : Icons.muteRecording
                        chosen: root.recordingController ? root.recordingController.muted : false
                        enabled: root.recordingController !== null
                        onTriggered: {
                            if (root.recordingController)
                                root.recordingController.setMuted(!root.recordingController.muted);
                        }
                    }
                    AppMenu {
                        id: referenceTuningSubmenu
                        previewTitle: qsTr("%1 Hz").arg(root.recordingController?.referenceA4Hz ?? 440)
                        previewIcon: Icons.tuning

                        title: qsTr("Reference tuning (A4)")
                        enabled: root.recordingController !== null

                        MenuRows {
                            menu: referenceTuningSubmenu
                            model: [432, 436, 440, 442, 444]

                            delegate: AppMenuItem {
                                required property int modelData

                                text: qsTr("%1 Hz").arg(modelData)
                                previewTitle: text
                                previewDetail: qsTr("%1 Hz").arg(root.recordingController?.referenceA4Hz ?? 440)
                                chosen: root.recordingController !== null
                                        && Math.abs(root.recordingController.referenceA4Hz - modelData) < 0.25
                                enabled: root.recordingController !== null
                                onTriggered: {
                                    if (root.recordingController)
                                        root.recordingController.setReferenceA4Hz(modelData);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
