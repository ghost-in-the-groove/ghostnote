// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel under the score (ADR-0265): a tool row, a ruler of the
// measures and sections as the song plays, and lanes stacked under it over one
// grid of measures and beats. Its time is the song as played, at the written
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
    property string activeTab: "piano-roll"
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
    readonly property string effectsTrackName: trackName.text.length > 0 ? trackName.text
                                                                         : qsTr("Track")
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
    property string masterPosition: "bottom"
    property int tracksRowHeight: 44
    /// Keeps the keyboard in the panel when what had it goes (ADR-0482): a
    /// lane that is hidden, a folded one that opens.
    readonly property Item keyboardRest: ({ "tracks": tracksTab, "piano-roll": rollTab,
                                            "instrument": instrumentTab, "rig": rigTab,
                                            "effects": effectsTab })[activeTab] ?? null
    /// The time the panel shows (ADR-0265): its view, its marks, its cursor
    /// and every move of them.
    readonly property TimeAxis axis: timeAxis

    signal seekRequested(real seconds)
    signal closeRequested
    /// The two-headed arrow asks for the panel across the whole window, or
    /// the score's width again.
    signal fullWidthToggled
    /// The top edge was dragged: the height the player gives the panel.
    signal heightChosen(int height)
    signal revealPartRequested()
    signal masterPositionChosen(string position)
    signal tracksRowHeightChosen(int height)
    signal tabRequested(string tab)
    /// The tracks list asks for a track's lane of `parameter` under the piano roll.
    signal mixLaneRequested(int track, string parameter)
    /// The tracks list asks for a track's effects.
    signal effectsRequested(int track)
    /// The window button asks for the tab in a window of its own.
    signal detachRequested
    /// A tab's menu was asked for (right click): where it docks, its window.
    signal tabMenuRequested(string tab, Item button)
    signal tuningRequested(int track)
    signal addTrackRequested
    signal noteAuditionRequested(int midi)

    /// The passage that repeats, in seconds of the sequence that plays, and
    /// whether it does.
    property real loopFrom: 0
    property real loopTo: 0
    property bool looping: false

    /// A passage to repeat was marked on the ruler, in those seconds.
    signal loopRequested(real from, real to)

    /// The score is folded: the panel stands in its place, with a line of
    /// tablature over the notes where the track has strings (ADR-0487).
    property bool scoreFolded: false
    /// The guide to the piano roll is open over it.
    property bool tourOpen: false
    /// The lane under the notes that the pointer is over.
    property var pointedLane: null
    signal scoreFoldRequested(bool folded)

    readonly property bool foldEdge: rollShown && atBottom
    readonly property bool scoreLine: foldEdge && scoreFolded && (notesLaneItem?.fretted ?? false)
    /// What stands over the tool row.
    readonly property real topRoom: (scoreLine ? Theme.scaled(100) : 0) + (foldEdge ? Theme.scaled(20) : 0)

    // The piano roll's columns (ADR-0487): the names and the keyboard, the
    // time, and a gutter for the scales and what lies out of sight.
    readonly property bool rollShown: activeTab === "piano-roll"
    readonly property real rollHead: rollState.isSlim("keys") || width < Theme.scaled(520)
                                     ? Theme.scaled(62) : Theme.laneHeader
    readonly property real rollGutter: Theme.scaled(32)
    /// Too low for its rows: only the song in little shows.
    readonly property bool rollMini: rollShown && height < Theme.scaled(250)
    readonly property real slimLane: Theme.scaled(22)
    readonly property bool fretAids: rollState.guitar && (notesLaneItem?.fretted ?? false)
    readonly property real timeWidth: Math.max(1, width - rollHead - rollGutter)

    onTracksRowHeightChanged: {
        if (trackSettings.rowHeight !== tracksRowHeight)
            trackSettings.rowHeight = tracksRowHeight;
    }

    QtObject {
        id: trackSettings
        property bool timeline: true
        property int rowHeight: root.tracksRowHeight
        property bool folded: false
        property int side: 530
        onRowHeightChanged: {
            if (rowHeight !== root.tracksRowHeight)
                root.tracksRowHeightChosen(rowHeight);
        }
    }
    /// The least height it shows at: its tool row, its ruler and a small lane.
    /// The panel spans the window (the window state's choice, set by Main).
    property bool fullWidth: false
    /// The height before a double click on the edge folded the panel.
    property int unfoldedHeight: 0

    /// Fold the panel to its least height, or unfold it to the height it had.
    function toggleFold() {
        if (height > smallest + 4) {
            unfoldedHeight = height;
            heightChosen(smallest);
        } else {
            heightChosen(unfoldedHeight > smallest ? unfoldedHeight : 300);
        }
    }

    /// The Effects tab folds to one line, without a row of tools over it
    /// (ADR-0484); the others keep their ruler and a small lane.
    readonly property int smallest: activeTab === "effects" && atBottom && docked
                                    ? Theme.scaled(48) : topRoom + Theme.panelRow + Theme.scaled(72)
    readonly property bool lined: activeTab === "effects" && atBottom && docked && height < overLine
    /// Where the line ends: nothing shows well between it and this.
    readonly property int overLine: Theme.scaled(88)
    /// `wanted` as a hand on the edge leaves it: a line, or higher than one.
    function settled(wanted: real): int {
        return activeTab === "effects" && docked && wanted < overLine ? smallest : Math.round(wanted);
    }

    property bool notesFolded: false
    property int notesGridDen: 0
    property NotesLaneView notesLaneItem: null
    property PitchHeaderView notesHeadItem: null
    property var recordingLaneItem: null
    /// The lane opened or touched last: the last to fold for want of room.
    property string lastLane

    readonly property var instrumentOpts: {
        const raw = root.lanes ? root.lanes.instrumentOptions : "";
        const opts = {
            next: false,
            others: false,
            left: false,
            labels: "none",
            overlay: "none"
        };
        for (const part of raw.split(";")) {
            const eq = part.indexOf("=");
            if (eq <= 0)
                continue;
            const k = part.slice(0, eq).trim();
            const v = part.slice(eq + 1).trim();
            if (k === "next")
                opts.next = (v === "1" || v === "true");
            else if (k === "others")
                opts.others = (v === "1" || v === "true");
            else if (k === "left")
                opts.left = (v === "1" || v === "true");
            else if (k === "labels" && (v === "notes" || v === "degrees" || v === "none"))
                opts.labels = v;
            else if (k === "overlay" && (v === "scale" || v === "chord" || v === "none"))
                opts.overlay = v;
        }
        return opts;
    }

    function setInstrumentOpt(patch) {
        if (!root.lanes)
            return;
        const next = Object.assign({}, instrumentOpts, patch);
        const tokens = [];
        if (next.next)
            tokens.push("next=1");
        if (next.others)
            tokens.push("others=1");
        if (next.labels !== "none")
            tokens.push("labels=" + next.labels);
        if (next.overlay !== "none")
            tokens.push("overlay=" + next.overlay);
        if (next.left)
            tokens.push("left=1");
        root.lanes.instrumentOptions = tokens.join(";");
    }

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
            const delta = event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y;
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
            makePane(activeTab, false);
            showCaret();
        } else {
            quantizePopup.close();
            humanizePopup.close();
            recordingPopover.close();
            recordingContextMenu.close();
            instrumentShowMenu.close();
            masterMenu.close();
            masterPopup.close();
        }
    }
    function paneLoader(tab: string): Loader {
        return tab === "tracks" ? tracksPaneLoader
             : tab === "effects" && effects ? effectsPaneLoader : null;
    }
    // The two panes with a row or a column for each track take the longest to
    // make: made when first shown and then kept, so that going back is at once.
    // `ahead`, in steps between frames, as the pointer rests on the tab: a click
    // finds it made, or makes what is left.
    function makePane(tab: string, ahead: bool) {
        const loader = paneLoader(tab);
        if (!loader || (ahead && loader.active))
            return;
        loader.asynchronous = ahead;
        loader.active = true;
    }
    Timer {
        id: resting

        property string tab

        interval: 80
        onTriggered: root.makePane(tab, true)
    }
    onEffectsChanged: {
        if (visible)
            makePane(activeTab, false);
    }
    /// Before another song shows: the rows of the tracks out of sight would be
    /// made again for it, and they go until they are shown. Not after: a song
    /// that is still being read has no pages, which hides the panel too.
    function letHiddenGo() {
        if (!visible || activeTab !== "tracks")
            tracksPaneLoader.active = false;
    }
    // Docked elsewhere, a tab has its pane there: two consoles would each write
    // how they show the song over the other.
    onTabsChanged: {
        if (!tabs.includes("tracks"))
            tracksPaneLoader.active = false;
        if (!tabs.includes("effects"))
            effectsPaneLoader.active = false;
    }
    /// The loader of the pane of `tab` to make ahead, if it is docked here.
    function paneAhead(tab: string): Loader {
        return tabs.includes(tab) ? paneLoader(tab) : null;
    }
    /// The next channels of the effects made ahead; false with none left.
    function makeMore(): bool {
        return effectsPaneLoader.item?.makeMore() ?? false;
    }
    onActiveTabChanged: {
        if (visible)
            makePane(activeTab, false);
        if (activeTab !== "piano-roll") {
            quantizePopup.close();
            humanizePopup.close();
            recordingPopover.close();
            recordingContextMenu.close();
        }
        if (activeTab !== "instrument")
            instrumentShowMenu.close();
        if (activeTab !== "tracks") {
            masterMenu.close();
            masterPopup.close();
        }
    }
    onRecordingControllerChanged: syncRecordingBinding()
    onRecordingLaneItemChanged: syncRecordingBinding()
    Component.onCompleted: {
        makePane(activeTab, false);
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

    // A lane asked for opens, whatever it was before.
    Connections {
        function onLaneOpened(lane) {
            root.lastLane = lane;
            rollState.fold(lane, false);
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
        following: root.playing && root.visible && root.activeTab === "piano-roll"
    }

    TrackIconPicker {
        id: caretIcons
        document: root.document
    }
    readonly property string caretIcon: (activeTab === "piano-roll" || activeTab === "instrument"
                                         || instrumentEditor.caretOnDrums)
        ? (root.document?.tracks[root.document.caretTrack]?.icon ?? "") : ""

    component TabPill: AbstractButton {
        id: tabButton

        property bool active: false
        /// The panel it shows (PanelLayout, ADR-0421).
        property string panel

        visible: root.tabs.includes(panel)
        onHoveredChanged: {
            if (hovered) {
                resting.tab = panel;
                resting.restart();
            } else if (resting.tab === panel) {
                resting.stop();
            }
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        Keys.onPressed: event => {
            if (root.docked && (event.key === Qt.Key_Menu
                    || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))) {
                root.tabMenuRequested(tabButton.panel, tabButton);
                event.accepted = true;
            }
        }

        TapHandler {
            acceptedButtons: Qt.RightButton
            enabled: root.docked
            onTapped: root.tabMenuRequested(tabButton.panel, tabButton)
        }

        property string glyph: PanelNames.icon(panel)
        // The effects have tools of their own after the tabs: with little width
        // the others keep their icons alone sooner.
        readonly property bool showLabel: tabButton.active
                                          || root.width >= (root.activeTab === "effects" ? Theme.scaled(800) : 520)
        readonly property bool showIcon: !showLabel || root.width >= 680
        // Leave room for the choosers after the tabs in a narrow panel.
        implicitWidth: showLabel ? tabContent.implicitWidth + (root.width < 680 ? 8 : 14)
                                 : Math.max(Theme.toolSmall, tabContent.implicitWidth + 8)
        padding: 0
        implicitHeight: Theme.panelRow - 2
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        ToolTip.visible: hovered && !showLabel
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tabButton.text
        Accessible.role: Accessible.PageTab
        Accessible.name: text
        Accessible.selected: active

        background: Rectangle {
            color: tabButton.hovered && !tabButton.active ? Theme.hover : "transparent"
            border.width: tabButton.visualFocus ? 2 : 0
            border.color: Theme.accentInk

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: toolRow.overflows ? 4 : 0 // the bar is there
                height: 2
                radius: 1
                visible: tabButton.active
                color: Theme.accentInk
            }
        }

        contentItem: Item {
            implicitWidth: tabContent.implicitWidth
            Row {
                id: tabContent
                anchors.centerIn: parent
                spacing: 4
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: tabButton.showIcon
                    path: tabButton.glyph
                    solid: tabButton.panel === "instrument" && instrumentEditor.caretOnDrums
                    color: tabButton.active ? Theme.accentInk : Theme.inkSoft
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: tabButton.showLabel
                    text: tabButton.text
                    font.pixelSize: Theme.fontBody
                    font.weight: tabButton.active ? Font.DemiBold : Font.Normal
                    color: tabButton.active ? Theme.ink : Theme.inkSoft
                }
            }
        }
    }

    component SplitToolButton: Rectangle {
        id: splitGroup

        required property string actionIcon
        required property string actionText
        required property string actionTip
        required property string optionsTip
        property string actionObjectName
        property string optionsObjectName
        property bool actionEnabled: true
        property bool popupOpened: false
        readonly property alias optionsButton: optionsBtn

        signal triggered
        signal optionsClicked

        implicitWidth: splitRow.implicitWidth + 4
        implicitHeight: Theme.toolSmall
        radius: Theme.radiusSmall
        color: Theme.hover
        border.width: 1
        border.color: Theme.line

        Row {
            id: splitRow

            anchors.centerIn: parent
            spacing: 1

            AbstractButton {
                id: actionBtn

                HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                objectName: splitGroup.actionObjectName
                text: splitGroup.actionText
                enabled: splitGroup.actionEnabled
                implicitWidth: Theme.toolSmall
                padding: 2
                implicitHeight: Theme.toolSmall - 4
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                opacity: enabled ? 1.0 : 0.38
                Accessible.role: Accessible.Button
                Accessible.name: text
                onClicked: splitGroup.triggered()

                background: Rectangle {
                    radius: Theme.radiusSmall - 2
                    color: !actionBtn.enabled ? "transparent"
                                              : actionBtn.pressed ? Theme.pressed
                                                                  : actionBtn.hovered ? Theme.hover
                                                                                      : "transparent"
                    border.width: actionBtn.visualFocus ? 2 : 0
                    border.color: Theme.accentInk
                }

                contentItem: Icon {
                    path: splitGroup.actionIcon
                }

                ToolTip.visible: hovered && !splitGroup.popupOpened
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: splitGroup.actionTip
            }

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 14
                color: Theme.line
            }

            AbstractButton {
                id: optionsBtn

                HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                objectName: splitGroup.optionsObjectName
                checked: splitGroup.popupOpened
                implicitWidth: 20
                implicitHeight: Theme.toolSmall - 4
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                Accessible.role: Accessible.Button
                Accessible.name: splitGroup.optionsTip
                onClicked: splitGroup.optionsClicked()

                background: Rectangle {
                    radius: Theme.radiusSmall - 2
                    color: optionsBtn.pressed
                           ? Theme.pressed
                           : optionsBtn.checked ? Theme.accentWash
                                                : optionsBtn.hovered ? Theme.hover : "transparent"
                    border.width: optionsBtn.visualFocus ? 2 : (optionsBtn.checked ? 1 : 0)
                    border.color: optionsBtn.visualFocus ? Theme.accentInk
                                                         : Qt.alpha(Theme.accentInk, 0.5)
                }

                contentItem: Item {
                    implicitWidth: 14
                    implicitHeight: 14

                    Icon {
                        anchors.centerIn: parent
                        width: 14
                        height: 14
                        path: Icons.chevronDown
                        color: optionsBtn.checked ? Theme.accentInk : Theme.inkSoft
                    }
                }

                ToolTip.visible: hovered && !splitGroup.popupOpened
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: splitGroup.optionsTip
            }
        }
    }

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

    // The top edge, dragged to give the panel its height; with the keyboard
    // on it, Up and Down do (ADR-0235).
    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }
    Item {
        id: edge

        objectName: "lowerPanelEdge"
        z: 2
        y: root.scoreLine ? tabLine.height : 0
        width: parent.width
        height: root.foldEdge ? Theme.scaled(20) : 5
        visible: root.atBottom
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Height of the lower panel")
        // Up from a line goes to the lowest it takes after it.
        Keys.onUpPressed: root.heightChosen(root.lined ? root.overLine : root.height + 16)
        Keys.onDownPressed: root.heightChosen(root.settled(root.height - 16))

        Rectangle {
            anchors.fill: parent
            visible: root.foldEdge
            color: Theme.desk
            border.width: 1
            border.color: Theme.line
        }
        Rectangle {
            anchors.centerIn: parent
            width: root.foldEdge ? 44 : 28
            height: root.foldEdge ? 3 : 2
            radius: height / 2
            color: edge.activeFocus ? Theme.accent : edgeHover.hovered ? Theme.inkSoft : Theme.faint
        }
        HoverHandler {
            id: edgeHover
        }
        MouseArea {
            property real pressedAt: 0
            property real heightAtPress: 0

            anchors.fill: parent
            cursorShape: Qt.SizeVerCursor
            // A double click folds the panel to its least, and unfolds it to
            // the height it had.
            onDoubleClicked: root.toggleFold()
            onPressed: mouse => {
                pressedAt = mapToItem(null, mouse.x, mouse.y).y;
                heightAtPress = root.height;
            }
            onPositionChanged: mouse => {
                if (!pressed)
                    return;
                const tall = root.settled(heightAtPress - (mapToItem(null, mouse.x, mouse.y).y
                                                           - pressedAt));
                // Too low for its rows, the piano roll folds to the song.
                root.heightChosen(root.foldEdge && tall < Theme.scaled(220) ? root.smallest : tall);
            }
        }

        component Fold: AbstractButton {
            id: fold

            required property bool folded

            visible: root.foldEdge
            height: parent.height
            implicitWidth: foldRow.implicitWidth + 16
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.name: folded ? qsTr("Open %1").arg(text) : qsTr("Fold %1: it stays in sight, in little").arg(text)

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }
            background: Rectangle {
                color: fold.pressed ? Theme.pressed : fold.hovered ? Theme.accentWash : "transparent"
                border.width: fold.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Item {
                Row {
                    id: foldRow

                    anchors.centerIn: parent
                    spacing: 3

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.scaled(14)
                        height: width
                        lineWidth: 2.6
                        path: fold.folded ? Icons.chevronRight : Icons.chevronDown
                        color: fold.hovered ? Theme.accentInk : Theme.inkSoft
                    }
                    PlainLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        text: fold.text
                        font.pixelSize: Theme.fontCaption
                        color: fold.hovered ? Theme.accentInk : Theme.inkSoft
                    }
                }
            }
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: Accessible.name
        }

        Fold {
            objectName: "rollFoldScore"
            text: qsTr("Score")
            folded: root.scoreFolded
            onClicked: {
                if (!folded && root.rollMini)
                    root.toggleFold();
                root.scoreFoldRequested(!folded);
            }
        }
        Fold {
            objectName: "rollFoldRoll"
            anchors.right: parent.right
            text: qsTr("Piano roll")
            folded: root.rollMini
            onClicked: {
                if (root.scoreFolded)
                    root.scoreFoldRequested(false);
                root.toggleFold();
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
                    notesContextMenu.targetLane = tabView;
                    notesContextMenu.overNote = onNote;
                    notesContextMenu.fretted = fretted;
                    notesContextMenu.canAddHere = canAddHere;
                    notesContextMenu.popup(tabView, x, y);
                }
            }
        }
        WheelHandler {
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => root.wheel({ modifiers: Qt.ControlModifier,
                                           angleDelta: event.angleDelta, x: event.x })
        }
        WheelHandler {
            acceptedModifiers: Qt.NoModifier
            onWheel: event => root.wheel({ modifiers: Qt.NoModifier,
                                           angleDelta: event.angleDelta, x: event.x })
        }
        Rectangle {
            visible: timeAxis.cursorShown
            x: root.rollHead + timeAxis.cursorX - 1
            width: 2
            height: parent.height
            color: Theme.beatInk
        }
    }

    // Pin the position chooser outside the scrolling tabs, even in a narrow window.
    Row {
        id: masterTools

        readonly property bool inlineMaster: root.masterPosition === "header"
            && root.width >= tabRow.implicitWidth + windowTools.implicitWidth + panelButtons.width
                             + masterHeader.width + positionButton.width + 36
        readonly property bool asButton: root.masterPosition === "button"
            || (root.masterPosition === "header" && !inlineMaster)
        onAsButtonChanged: {
            if (!asButton)
                masterPopup.close();
        }

        visible: root.activeTab === "tracks"
        anchors.right: panelButtons.left
        anchors.rightMargin: 2
        anchors.verticalCenter: toolRow.verticalCenter
        spacing: 2

        Item {
            id: masterHeader

            visible: masterTools.inlineMaster
            width: Theme.scaled(300)
            height: Theme.toolSmall
        }

        IconButton {
            id: masterButton

            objectName: "masterButton"
            visible: masterTools.asButton
            implicitWidth: Theme.toolSmall
            implicitHeight: Theme.toolSmall
            iconPath: Icons.sound
            tip: qsTr("Master")
            checked: masterPopup.visible
            onClicked: masterPopup.visible ? masterPopup.close() : masterPopup.open()
        }

        IconButton {
            id: positionButton

            objectName: "masterPositionButton"
            implicitWidth: Theme.toolSmall
            implicitHeight: Theme.toolSmall
            iconPath: masterTools.asButton || masterTools.inlineMaster ? Icons.chevronDown : Icons.sound
            tip: qsTr("Master position")
            checked: masterMenu.opened
            onClicked: masterMenu.opened ? masterMenu.close() : masterMenu.popup(positionButton, 0, height + 4)
        }
    }

    Sheet {
        id: masterPopup

        parent: masterButton
        x: parent.width - width
        y: parent.height + 4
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
            visible: masterPopup.visible
        }
    }

    AppMenu {
        id: masterMenu

        objectName: "masterPositionMenu"
        title: qsTr("Master position")

        AppMenuItem {
            text: qsTr("Below tracks")
            chosen: root.masterPosition === "bottom"
            onTriggered: root.masterPositionChosen("bottom")
        }

        AppMenuItem {
            text: qsTr("Above tracks")
            chosen: root.masterPosition === "top"
            onTriggered: root.masterPositionChosen("top")
        }

        AppMenuItem {
            text: qsTr("Adaptive header")
            chosen: root.masterPosition === "header"
            onTriggered: root.masterPositionChosen("header")
        }

        AppMenuItem {
            text: qsTr("Button only")
            chosen: root.masterPosition === "button"
            onTriggered: root.masterPositionChosen("button")
        }
    }

    // The line under the tool row, where the tab has no ruler.
    Rectangle {
        y: Theme.panelRow - 1
        width: parent.width
        height: 1
        color: Theme.line
        visible: !root.lined && (root.activeTab === "tracks" || root.activeTab === "instrument"
                 || root.activeTab === "rig" || root.activeTab === "effects")
    }

    // The tool row: what the panel shows, then its zoom and its lanes. In a
    // narrow panel it scrolls beside the panel's own buttons.
    Flickable {
        id: toolRow

        readonly property bool overflows: contentWidth > width
        /// Before the tabs, between them and the window's own buttons, and
        /// after these.
        readonly property int gaps: 24

        clip: true
        contentWidth: Math.max(width, tabRow.implicitWidth + windowTools.implicitWidth + gaps)
        contentHeight: height
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.HorizontalFlick
        ScrollBar.horizontal: Scroll {
            implicitHeight: 4
            padding: 0
        }

        objectName: "lowerToolRow"
        visible: !root.lined
        y: root.topRoom + 1
        width: Math.max(0, panelButtons.x - (masterTools.visible ? masterTools.width + 2 : 0))
        height: Theme.panelRow - 1

        /// What is left between the last tab and the window's own buttons for
        /// a chooser that follows the tabs (the rig's name, the chain's
        /// picker): with it as wide as this the row just fits.
        readonly property real chooserRoom: width - windowTools.width - gaps
                                            - (effectsTab.x + effectsTab.width + tabRow.spacing)

        SidewaysWheel { view: toolRow }

        Row {
            id: tabRow
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            TabPill {
                id: tracksTab

                objectName: "lowerTabTracks"
                panel: "tracks"
                text: qsTr("Tracks")
                active: root.activeTab === "tracks"
                onClicked: root.tabRequested("tracks")
            }
            TabPill {
                id: rollTab

                objectName: "lowerTabPianoRoll"
                panel: "piano-roll"
                text: qsTr("Piano roll")
                active: root.activeTab === "piano-roll"
                onClicked: root.tabRequested("piano-roll")
            }
            TabPill {
                id: instrumentTab

                objectName: "lowerTabInstrument"
                panel: "instrument"
                glyph: instrumentEditor.caretOnDrums ? Icons.instrument(root.caretIcon)
                       : instrumentEditor.caretFretted ? Icons.fretboard : Icons.keyboardKeys
                text: instrumentEditor.caretOnDrums ? qsTr("Percussion")
                      : instrumentEditor.caretFretted ? qsTr("Fretboard") : qsTr("Keyboard")
                active: root.activeTab === "instrument"
                onClicked: root.tabRequested("instrument")
            }
            TabPill {
                id: rigTab

                objectName: "lowerTabRig"
                panel: "rig"
                text: qsTr("Rig")
                active: root.activeTab === "rig"
                onClicked: root.tabRequested("rig")
            }
            TabPill {
                id: effectsTab

                objectName: "lowerTabEffects"
                panel: "effects"
                text: qsTr("Effects")
                active: root.activeTab === "effects"
                onClicked: root.tabRequested("effects")
            }

            // Which rig the Rig tab shows when the track has several: one
            // chip each, the one that plays at the caret marked; made only
            // while the tab shows.
            Loader {
                anchors.verticalCenter: parent.verticalCenter
                active: root.activeTab === "rig" && root.rig !== null && root.rig.ready
                visible: active
                sourceComponent: Row {
                    spacing: 6

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1
                        height: 14
                        color: Theme.line
                    }
                    // The rig's name opens the browser of rigs (ADR-0441, section 4).
                    Chip {
                        objectName: "lowerRigName"
                        anchors.verticalCenter: parent.verticalCenter
                        // It gives way to the window's buttons in a narrow
                        // panel, past its divider.
                        width: Math.min(implicitWidth, Math.max(48, toolRow.chooserRoom - 7))
                        text: root.rig.hasRig ? root.rig.rigName : qsTr("Choose a rig")
                        on: root.rig.browsing
                        // A long name is cut: the tip says it whole.
                        tip: Accessible.name
                        Accessible.name: root.rig.hasRig
                                         ? qsTr("Rig %1, choose another").arg(root.rig.rigName)
                                         : qsTr("Choose a rig")
                        onClicked: root.rig.browsing ? root.rig.browsing = false : root.rig.browse()
                    }
                    Repeater {
                        model: root.rig.rigs.length > 1 ? root.rig.rigs : []

                        delegate: Chip {
                            required property var modelData

                            objectName: "lowerRigChip"
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.name
                            on: modelData.shown
                            tip: modelData.note
                            Accessible.name: modelData.playing
                                             ? qsTr("Rig %1, %2, the song plays it here").arg(modelData.name).arg(modelData.note)
                                             : qsTr("Rig %1, %2").arg(modelData.name).arg(modelData.note)
                            onClicked: root.rig.showRig(modelData.id)

                            // The rig that sounds at the caret.
                            Rectangle {
                                visible: parent.modelData.playing
                                x: parent.width - width - 3
                                y: 3
                                width: 6
                                height: 6
                                radius: 3
                                color: Theme.accentInk
                                Accessible.ignored: true
                            }
                        }
                    }
                }
            }

            // The Effects tab's two views and, while one track shows, which:
            // the caret's, a bus or the master. Made only while the tab shows.
            Loader {
                anchors.verticalCenter: parent.verticalCenter
                active: root.activeTab === "effects" && root.effects !== null
                visible: active
                sourceComponent: Row {
                    spacing: 6

                    EffectsBar {
                        id: effectsViews
                        anchors.verticalCenter: parent.verticalCenter
                        desk: effectsPaneLoader.item
                        worded: root.width >= Theme.scaled(1080)
                    }
                    Picker {
                        id: chainPicker
                        readonly property var chains: ["track", "reverb", "delay", "master"]
                        readonly property int channel: root.effects.track >= 0
                            ? root.effects.track : (root.document?.caretTrack ?? -1)
                        icons: channel >= 0 ? [Icons.instrument(root.document?.tracks[channel]?.icon ?? "")] : []
                        editableIcons: channel >= 0
                        iconSolid: true
                        onEditIcon: index => {
                            if (index === 0) {
                                popup.close();
                                caretIcons.openFor(channel, chainPicker);
                            }
                        }

                        objectName: "lowerEffectsChain"
                        visible: !(effectsPaneLoader.item?.named ?? true)
                        anchors.verticalCenter: parent.verticalCenter
                        // 180 px when there is room, less beside the window's
                        // own buttons in a narrow panel.
                        implicitWidth: Math.max(0, Math.min(180, toolRow.chooserRoom - effectsViews.width - 6))
                        implicitHeight: Theme.toolSmall
                        takesFocus: false
                        font.pixelSize: Theme.fontSmall
                        model: [root.effects.track >= 0 ? root.document.trackNames[root.effects.track] ?? root.effectsTrackName : root.effectsTrackName, qsTr("Reverb bus"), qsTr("Delay bus"),
                            qsTr("Master")]
                        swatches: [Theme.trackHue(Math.max(0, channel)),
                            "transparent", "transparent", "transparent"]
                        currentIndex: Math.max(0, chains.indexOf(root.effects.chain))
                        onActivated: index => {
                            root.effects.pinnedTrack = -1;
                            root.effects.chain = chains[index];
                        }
                        Accessible.name: qsTr("Chain of effects")
                    }
                }
            }

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 14
                color: Theme.line
                visible: trackName.text.length > 0 && root.activeTab === "piano-roll"
            }

            // The caret's track, in its icon and hue.
            ConsoleButton {
                anchors.verticalCenter: parent.verticalCenter
                visible: (root.activeTab === "piano-roll" || root.activeTab === "instrument")
                         && root.caretIcon.length > 0
                id: caretTile
                width: Theme.toolSmall
                solid: true
                checked: true
                hint: qsTr("Change icon")
                path: Icons.instrument(root.caretIcon)
                tint: Theme.trackHue(root.document ? root.document.caretTrack : 0)
                onClicked: caretIcons.openFor(root.document.caretTrack, this)
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: caretIcons.openFor(root.document.caretTrack, caretTile)
                }
            }
            PlainLabel {
                id: trackName

                anchors.verticalCenter: parent.verticalCenter
                visible: (root.activeTab === "piano-roll" || root.activeTab === "instrument")
                         && text.length > 0 && root.width >= Theme.scaled(1100)
                width: Math.min(implicitWidth, Theme.scaled(140))
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: {
                    const names = root.document ? root.document.trackNames : [];
                    return root.document && root.document.caretTrack >= 0
                           && root.document.caretTrack < names.length
                           ? names[root.document.caretTrack] : "";
                }
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.activeTab === "tracks" && root.document !== null && root.width >= Theme.scaled(940)
                leftPadding: 6
                text: {
                    if (!root.document)
                        return "";
                    const total = root.document.trackNames.length;
                    if (!root.document.multiTrack)
                        return qsTr("%n tracks", "", total);
                    const shown = root.document.visibleTrackCount;
                    return shown < total ? qsTr("%1 of %2 shown").arg(shown).arg(total)
                                         : qsTr("All %1 shown").arg(total);
                }
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
        }

        Row {
            id: windowTools

            anchors.right: parent.right
            anchors.rightMargin: 2
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            Loader {
                // In the narrowest panel the tabs and the window's buttons alone.
                active: root.activeTab === "effects" && root.effects !== null && root.width >= Theme.scaled(360)
                visible: active
                anchors.verticalCenter: parent.verticalCenter
                sourceComponent: EffectsBar {
                    objectName: "effectsTools"
                    desk: effectsPaneLoader.item
                    trailing: true
                    worded: root.width >= Theme.scaled(1060)
                }
            }

            Row {
                visible: root.activeTab === "piano-roll"
                spacing: 2

                RollTools {
                    anchors.verticalCenter: parent.verticalCenter
                    rightPadding: 4
                    roll: rollState
                    lane: root.notesLaneItem
                    words: root.width >= Theme.scaled(1240)
                    icon: root.caretIcon
                }

                Rectangle {
                    id: notesModeToggle

                    objectName: "lowerNotesModeToggle"
                    anchors.verticalCenter: parent.verticalCenter
                    implicitWidth: modeRow.implicitWidth + 4
                    implicitHeight: Theme.toolSmall
                    radius: Theme.radiusSmall
                    color: Theme.hover
                    border.width: 1
                    border.color: Theme.line

                    Row {
                        id: modeRow

                        anchors.centerIn: parent
                        spacing: 2

                        AbstractButton {
                            id: writtenModeButton

                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            objectName: "lowerNotesModeWritten"
                            text: qsTr("Written")
                            checked: !(root.lanes && root.lanes.playedMode)
                            implicitWidth: writtenLabel.implicitWidth + 14
                            implicitHeight: Theme.toolSmall - 4
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            Accessible.role: Accessible.RadioButton
                            Accessible.checked: checked
                            Accessible.name: text
                            onClicked: {
                                if (root.lanes)
                                    root.lanes.playedMode = false;
                            }

                            background: Rectangle {
                                radius: Theme.radiusSmall - 2
                                color: writtenModeButton.pressed
                                       ? Theme.pressed
                                       : writtenModeButton.checked ? Theme.accentWash
                                                                   : writtenModeButton.hovered
                                                                     ? Theme.hover : "transparent"
                                border.width: writtenModeButton.visualFocus
                                              ? 2 : (writtenModeButton.checked ? 1 : 0)
                                border.color: writtenModeButton.visualFocus
                                              ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.5)
                            }

                            contentItem: PlainLabel {
                                id: writtenLabel

                                text: writtenModeButton.text
                                font.pixelSize: Theme.fontSmall
                                color: writtenModeButton.checked ? Theme.accentInk : Theme.inkSoft
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }

                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: KeyMap.tip(qsTr("Edit written notes and rhythm"),
                                                     KeyMap.labels["roll.togglePlayedMode"] ?? "")
                        }

                        AbstractButton {
                            id: playedModeButton

                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            objectName: "lowerNotesModePlayed"
                            text: qsTr("Played")
                            checked: root.lanes ? root.lanes.playedMode : false
                            implicitWidth: playedLabel.implicitWidth + 14
                            implicitHeight: Theme.toolSmall - 4
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            Accessible.role: Accessible.RadioButton
                            Accessible.checked: checked
                            Accessible.name: text
                            onClicked: {
                                if (root.lanes)
                                    root.lanes.playedMode = true;
                            }

                            background: Rectangle {
                                radius: Theme.radiusSmall - 2
                                color: playedModeButton.pressed
                                       ? Theme.pressed
                                       : playedModeButton.checked ? Theme.accentWash
                                                                  : playedModeButton.hovered
                                                                    ? Theme.hover : "transparent"
                                border.width: playedModeButton.visualFocus
                                              ? 2 : (playedModeButton.checked ? 1 : 0)
                                border.color: playedModeButton.visualFocus
                                              ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.5)
                            }

                            contentItem: PlainLabel {
                                id: playedLabel

                                text: playedModeButton.text
                                font.pixelSize: Theme.fontSmall
                                color: playedModeButton.checked ? Theme.accentInk : Theme.inkSoft
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }

                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: KeyMap.tip(qsTr("Edit played start and length"),
                                                     KeyMap.labels["roll.togglePlayedMode"] ?? "")
                        }
                    }
                }

                SplitToolButton {
                    id: quantizeGroup

                    objectName: "lowerQuantizeGroup"
                    anchors.verticalCenter: parent.verticalCenter
                    actionObjectName: "lowerQuantizeButton"
                    optionsObjectName: "lowerQuantizeOptionsButton"
                    actionIcon: Icons.quantize
                    actionText: qsTr("Quantize")
                    actionTip: KeyMap.tip(qsTr("Quantize played starts"),
                                          KeyMap.labels["roll.quantize"] ?? "")
                    optionsTip: qsTr("Quantize options")
                    actionEnabled: root.document !== null
                    popupOpened: quantizePopup.opened
                    onTriggered: {
                        if (!root.document)
                            return;
                        const den = root.lanes ? root.lanes.quantizeGridDen : 16;
                        const strength = root.lanes ? root.lanes.quantizeStrength : 1.0;
                        const swing = root.lanes ? root.lanes.quantizeSwing : 0.0;
                        root.document.quantizePlayedStarts(1, den, strength, swing);
                    }
                    onOptionsClicked: quantizePopup.opened ? quantizePopup.close()
                                                           : quantizePopup.open()
                }

                SplitToolButton {
                    id: humanizeGroup

                    objectName: "lowerHumanizeGroup"
                    anchors.verticalCenter: parent.verticalCenter
                    actionObjectName: "lowerHumanizeButton"
                    optionsObjectName: "lowerHumanizeOptionsButton"
                    actionIcon: Icons.humanize
                    actionText: qsTr("Humanize")
                    actionTip: KeyMap.tip(qsTr("Humanize notes"),
                                          KeyMap.labels["roll.humanize"] ?? "")
                    optionsTip: qsTr("Humanize options")
                    actionEnabled: root.document !== null
                    popupOpened: humanizePopup.opened
                    onTriggered: {
                        if (!root.document)
                            return;
                        root.document.humanizeSelectedNotes(
                            root.lanes ? root.lanes.humanizeAmount : 0.35);
                    }
                    onOptionsClicked: humanizePopup.opened ? humanizePopup.close()
                                                           : humanizePopup.open()
                }

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: 14
                    color: Theme.line
                }

                IconButton {
                    objectName: "lowerZoomOut"
                    iconPath: Icons.zoomOut
                    tip: qsTr("Zoom out")
                    keys: KeyMap.labels["panel.zoomOut"] ?? ""
                    enabled: timeAxis.canZoomOut
                    onClicked: timeAxis.zoomOut()
                }
                IconButton {
                    objectName: "lowerZoomIn"
                    iconPath: Icons.zoomIn
                    tip: qsTr("Zoom in")
                    keys: KeyMap.labels["panel.zoomIn"] ?? ""
                    enabled: timeAxis.canZoomIn
                    onClicked: timeAxis.zoomIn()
                }
                IconButton {
                    iconPath: Icons.wholeSong
                    tip: qsTr("The whole song")
                    keys: KeyMap.labels["panel.wholeSong"] ?? ""
                    onClicked: timeAxis.showWholeSong()
                }
                IconButton {
                    id: lanesButton

                    readonly property bool hasHidden: root.lanes !== null
                                                      && root.lanes.hasHiddenLanes
                    readonly property bool hasHiddenWithPoints: root.lanes !== null
                                                                && root.lanes.hasHiddenWithPoints

                    iconPath: Icons.lanes
                    tip: hasHiddenWithPoints
                         ? qsTr("Lanes (folded lanes contain automation points)")
                         : qsTr("Lanes")
                    onClicked: lanesMenu.popup(lanesButton, 0, lanesButton.height + 4)

                    Rectangle {
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 4
                        width: lanesButton.hasHiddenWithPoints ? 7 : 6
                        height: width
                        radius: width / 2
                        color: Theme.accent
                        border.width: lanesButton.hasHiddenWithPoints ? 1 : 0
                        border.color: Theme.surface
                        visible: lanesButton.hasHiddenWithPoints
                    }
                }
                IconButton {
                    id: rollShowButton

                    objectName: "rollShowButton"
                    iconPath: Icons.eye
                    tip: qsTr("What the piano roll shows, and the height of its rows")
                    onClicked: rollShowMenu.popup(rollShowButton, 0, rollShowButton.height + 4)

                    RollShowMenu {
                        id: rollShowMenu

                        objectName: "rollShowMenu"
                        roll: rollState
                        lane: root.notesLaneItem
                        tour: root.tourOpen
                        canFoldScore: root.foldEdge
                        scoreFolded: root.scoreFolded
                        onTourToggled: root.tourOpen = !root.tourOpen
                        onScoreFoldToggled: root.scoreFoldRequested(!root.scoreFolded)
                    }
                }
            }

            Row {
                visible: root.activeTab === "tracks"
                spacing: 4

                Row {
                    id: widthActions

                    readonly property TracksPane pane: tracksPaneLoader.item
                    visible: pane !== null && pane.timeline && !pane.folded
                    anchors.verticalCenter: parent.verticalCenter

                    IconButton {
                        objectName: "tracksNarrow"
                        implicitWidth: 22
                        implicitHeight: Theme.toolSmall
                        padding: 3
                        iconPath: Icons.trackNarrow
                        enabled: widthActions.pane !== null && widthActions.pane.side > widthActions.pane.minimum
                        tip: qsTr("Narrow track controls")
                        onClicked: {
                            const pane = widthActions.pane;
                            pane.resizeSide(pane.showValues ? 415 : pane.shortNames ? pane.minimum : 318);
                        }
                    }
                    IconButton {
                        objectName: "tracksWiden"
                        implicitWidth: 22
                        implicitHeight: Theme.toolSmall
                        padding: 3
                        iconPath: Icons.chevronRight
                        enabled: widthActions.pane !== null && widthActions.pane.side < widthActions.pane.maximum
                        tip: qsTr("Widen track controls")
                        onClicked: {
                            const pane = widthActions.pane;
                            pane.resizeSide(pane.shortNames ? 415 : pane.showValues ? pane.maximum : 530);
                        }
                    }
                }

                IconButton {
                    objectName: "tracksDensity"
                    iconPath: Icons.trackDensity
                    checked: trackSettings.rowHeight <= 36
                    tip: qsTr("Compact track rows")
                    onClicked: trackSettings.rowHeight = checked ? 44 : 36
                }

                IconButton {
                    objectName: "tracksTimeline"
                    visible: root.width >= 460
                    iconPath: Icons.pianoRoll
                    checked: trackSettings.timeline
                    tip: checked ? qsTr("Show track table") : qsTr("Show track timeline")
                    onClicked: trackSettings.timeline = !trackSettings.timeline
                }

                IconButton {
                    objectName: "lowerShowAll"
                    visible: root.document !== null && root.document.multiTrack
                             && root.document.visibleTrackCount < root.document.trackNames.length
                    iconPath: Icons.showAllTracks
                    tip: qsTr("Show all")
                    onClicked: root.document.showAllTracks()
                }

                IconButton {
                    id: lowerAllTracksBtn

                    objectName: "lowerAllTracksButton"
                    visible: root.document !== null && root.document.trackNames.length > 1
                    iconPath: Icons.allTracks
                    checked: root.document ? root.document.multiTrack : false
                    tip: root.document && root.document.multiTrack
                         ? qsTr("Showing multiple tracks — switch to active track only")
                         : qsTr("Show multiple tracks in the score")
                    onClicked: {
                        if (root.document)
                            root.document.multiTrack = !root.document.multiTrack;
                    }

                    Rectangle {
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 4
                        width: 6
                        height: 6
                        radius: 3
                        color: Theme.accent
                        visible: root.document !== null && root.document.multiTrack
                                 && root.document.visibleTrackCount < root.document.trackNames.length
                    }
                }

                IconButton {
                    id: lowerAddTrackBtn

                    objectName: "lowerAddTrackButton"
                    visible: root.document !== null
                    iconPath: Icons.plus
                    tip: qsTr("Add track…")
                    onClicked: root.addTrackRequested()
                }
            }

            Item {
                id: percussionTools
                visible: root.activeTab === "instrument" && instrumentEditor.caretOnDrums
                anchors.verticalCenter: parent.verticalCenter
                width: childrenRect.width
                height: Theme.toolSmall
            }

            Row {
                visible: root.activeTab === "instrument" && !instrumentEditor.caretOnDrums
                spacing: 4

                PlainLabel {
                    objectName: "lowerChordName"
                    anchors.verticalCenter: parent.verticalCenter
                    text: instrumentPaneLoader.item?.chordName ?? ""
                    visible: text.length > 0
                    textFormat: Text.PlainText
                    width: Math.min(implicitWidth, Theme.scaled(112))
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.accentInk
                }

                AbstractButton {
                    id: instrumentShowButton
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    ToolTip.visible: hovered && !checked
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: text

                    objectName: "lowerInstrumentShowButton"
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Show")
                    implicitWidth: showBtnRow.implicitWidth + 16
                    implicitHeight: Theme.toolSmall
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    checked: instrumentShowMenu.opened
                    Accessible.role: Accessible.Button
                    Accessible.name: text
                    onClicked: instrumentShowMenu.opened
                               ? instrumentShowMenu.close()
                               : instrumentShowMenu.popup(instrumentShowButton, 0,
                                                          instrumentShowButton.height + 4)

                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: instrumentShowButton.pressed
                               ? Theme.pressed
                               : instrumentShowButton.checked ? Theme.accentWash
                                                              : instrumentShowButton.hovered
                                                                ? Theme.hover : "transparent"
                        border.width: instrumentShowButton.visualFocus ? 2 : 1
                        border.color: instrumentShowButton.visualFocus
                                      ? Theme.accentInk
                                      : (instrumentShowButton.checked
                                         ? Qt.alpha(Theme.accentInk, 0.5) : Theme.line)
                    }

                    contentItem: Item {
                        Row {
                            id: showBtnRow

                            anchors.centerIn: parent
                            spacing: 4

                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                path: Icons.eye
                                color: instrumentShowButton.checked ? Theme.accentInk : Theme.ink
                            }
                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 14
                                height: 14
                                path: Icons.chevronDown
                                color: instrumentShowButton.checked
                                       ? Theme.accentInk : Theme.inkSoft
                            }
                        }
                    }
                }
            }
        }

        AppMenu {
            id: instrumentShowMenu
            previewTitle: root.effectsTrackName
            previewIcon: Icons.tuning

            objectName: "lowerInstrumentShowMenu"

            AppMenuItem {
                objectName: "lowerInstrumentShowNext"
                previewTitle: chosen ? qsTr("Hide %1").arg(text) : qsTr("Show %1").arg(text)
                previewIcon: chosen ? Icons.eyeOff : Icons.eye
                text: qsTr("Next notes")
                chosen: root.instrumentOpts.next
                onTriggered: root.setInstrumentOpt({ next: !root.instrumentOpts.next })
            }
            AppMenuItem {
                objectName: "lowerInstrumentShowOthers"
                previewTitle: chosen ? qsTr("Hide %1").arg(text) : qsTr("Show %1").arg(text)
                previewIcon: chosen ? Icons.eyeOff : Icons.eye
                text: qsTr("Other tracks")
                chosen: root.instrumentOpts.others
                onTriggered: root.setInstrumentOpt({ others: !root.instrumentOpts.others })
            }
            AppMenuItem {
                objectName: "lowerInstrumentShowLeftHanded"
                previewTitle: chosen ? qsTr("Off") : text
                previewDetail: root.effectsTrackName
                text: qsTr("Left-handed neck")
                enabled: instrumentEditor.caretFretted
                chosen: root.instrumentOpts.left
                onTriggered: root.setInstrumentOpt({ left: !root.instrumentOpts.left })
            }
            AppMenuSeparator {}
            AppMenu {
                id: instrumentLabelsMenu
                previewChoices: true
                previewDetail: root.effectsTrackName
                previewIcon: Icons.notesByClick

                title: qsTr("Labels")

                AppMenuItem {
                    text: qsTr("Off")
                    chosen: root.instrumentOpts.labels === "none"
                    onTriggered: root.setInstrumentOpt({ labels: "none" })
                }
                AppMenuItem {
                    text: qsTr("Note names")
                    chosen: root.instrumentOpts.labels === "notes"
                    onTriggered: root.setInstrumentOpt({ labels: "notes" })
                }
                AppMenuItem {
                    text: qsTr("Scale degrees")
                    chosen: root.instrumentOpts.labels === "degrees"
                    onTriggered: root.setInstrumentOpt({ labels: "degrees" })
                }
            }
            AppMenu {
                id: instrumentOverlayMenu
                previewChoices: true
                previewDetail: root.effectsTrackName
                previewIcon: Icons.tuning

                title: qsTr("Overlay")

                AppMenuItem {
                    text: qsTr("Off")
                    chosen: root.instrumentOpts.overlay === "none"
                    onTriggered: root.setInstrumentOpt({ overlay: "none" })
                }
                AppMenuItem {
                    text: qsTr("Key scale")
                    chosen: root.instrumentOpts.overlay === "scale"
                    onTriggered: root.setInstrumentOpt({ overlay: "scale" })
                }
                AppMenuItem {
                    text: qsTr("Chord tones")
                    chosen: root.instrumentOpts.overlay === "chord"
                    onTriggered: root.setInstrumentOpt({ overlay: "chord" })
                }
            }
        }

        AppMenu {
            id: lanesMenu
            objectName: "lowerLanesMenu"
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

        Sheet {
            id: quantizePopup

            objectName: "lowerQuantizePopup"
            parent: quantizeGroup.optionsButton
            x: quantizeGroup.optionsButton.width - width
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
                    active: quantizePopup.visible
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

        Sheet {
            id: humanizePopup

            objectName: "lowerHumanizePopup"
            parent: humanizeGroup.optionsButton
            x: humanizeGroup.optionsButton.width - width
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
                    active: humanizePopup.visible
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

    // The panel's own buttons, always in view.
    Row {
        id: panelButtons

        visible: !root.lined
        anchors.right: parent.right
        anchors.rightMargin: 6
        anchors.verticalCenter: toolRow.verticalCenter
        spacing: 2

        IconButton {
            objectName: "lowerDetach"
            visible: root.docked
            iconPath: Icons.popOut
            tip: qsTr("In a window of its own")
            onClicked: root.detachRequested()
        }

        IconButton {
            objectName: "lowerFullWidth"
            visible: root.atBottom
            iconPath: Icons.expandWidth
            tip: root.fullWidth ? qsTr("Panel as wide as the score")
                                : qsTr("Panel across the whole window")
            checked: root.fullWidth
            onClicked: root.fullWidthToggled()
        }

        IconButton {
            objectName: "lowerClose"
            iconPath: Icons.close
            tip: qsTr("Close")
            keys: KeyMap.labels["view.pianoRoll"] ?? ""
            onClicked: root.closeRequested()
        }
    }

    // The tracks visibility and mix list, shown under the Tracks tab.
    Loader {
        id: tracksPaneLoader

        objectName: "tracksPaneLoader"
        y: Theme.panelRow
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: false
        visible: root.activeTab === "tracks"
        sourceComponent: TracksPane {
            objectName: "tracksPane"
            masterAbove: root.masterPosition === "top"
            masterHost: masterTools.inlineMaster ? masterHeader : masterTools.asButton ? masterPopupHost : null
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
        objectName: "percussionLoader"
        y: Theme.panelRow
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: root.activeTab === "instrument" && instrumentEditor.caretOnDrums
        visible: active
        sourceComponent: PercussionPane {
            toolbarHost: percussionTools
            document: root.document
            position: root.playing && root.cursorSeconds >= 0 ? root.cursorSeconds * root.cursorSpeed : -1
            onAudition: midi => root.noteAuditionRequested(midi)
        }
    }

    // The interactive fretboard / keyboard view, shown under the Fretboard/Keyboard tab.
    Loader {
        id: instrumentPaneLoader

        objectName: "instrumentPaneLoader"
        y: Theme.panelRow
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: root.activeTab === "instrument"
        visible: active && !instrumentEditor.caretOnDrums
        sourceComponent: InstrumentView {
            objectName: "instrumentView"
            document: root.document
            editor: instrumentEditor
            axis: timeAxis
            playing: root.playing
            optionsState: root.lanes ? root.lanes.instrumentOptions : ""
            trackHues: Theme.trackHues
            surface: Theme.surface
            bar: Theme.bar
            lineColour: Theme.line
            ink: Theme.ink
            inkSoft: Theme.inkSoft
            accent: Theme.accent
            accentInk: Theme.accentInk
            accentWash: Theme.accentWash
            font.pixelSize: Theme.fontCaption
            activeFocusOnTab: true
            Accessible.role: Accessible.Pane
            Accessible.name: instrumentEditor.caretFretted
                             ? qsTr("Fretboard") : qsTr("Keyboard")
            onNoteAuditionRequested: midi => root.noteAuditionRequested(midi)
        }
    }

    // The guitar rig of the caret's track, shown under the Rig tab
    // (ADR-0441); made only while the tab shows.
    Loader {
        id: rigPaneLoader

        objectName: "rigPaneLoader"
        y: Theme.panelRow
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: root.activeTab === "rig" && root.rig !== null
        visible: active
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
        y: root.lined ? 0 : Theme.panelRow
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: false
        visible: root.activeTab === "effects"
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

    // The guide, a step at a time.
    Loader {
        id: rollTour

        objectName: "rollTourLoader"
        y: root.topRoom + Theme.panelRow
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

        y: rollTour.y + rollTour.height
        width: parent.width
        active: root.rollShown && !root.rollMini && root.notesLaneItem !== null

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
        height: visible ? ruler.wantedHeight : 0
        color: Theme.surface
        visible: root.rollShown && !root.rollMini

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
        WheelHandler {
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => root.wheel({
                modifiers: Qt.ControlModifier,
                angleDelta: event.angleDelta,
                x: event.x
            })
        }
        WheelHandler {
            acceptedModifiers: Qt.NoModifier
            onWheel: event => root.wheel({
                modifiers: Qt.NoModifier,
                angleDelta: event.angleDelta,
                x: event.x
            })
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
        readonly property bool shown: root.rollShown && !root.rollMini
                                      && root.lanes !== null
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
        visible: root.rollShown && !root.rollMini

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
                            glyph: laneRow.kind === "dynamics" ? Icons.dynamics
                                 : laneRow.kind === "recording" ? Icons.recording
                                 : laneRow.kind === "effect" ? Icons.drive
                                 : laneRow.lane === "pan" ? Icons.pan : Icons.sound
                            text: laneRow.name
                            folded: laneRow.slim
                            thin: root.rollHead < Theme.laneHeader
                            onClicked: {
                                root.lastLane = laneRow.lane;
                                rollState.fold(laneRow.lane, !laneRow.slim);
                            }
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
                                checked: recordingPopover.opened
                                tip: qsTr("Recording options")
                                onClicked: {
                                    recordingPopover.anchorItem = recordingOptionsButton;
                                    if (recordingPopover.opened)
                                        recordingPopover.close();
                                    else
                                        recordingPopover.open();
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
                            width: root.rollGutter
                            height: parent.height
                            visible: !laneRow.slim && laneRow.kind !== "notes"

                            Repeater {
                                model: laneRow.kind === "dynamics" && dynamicsLoader.item
                                       ? dynamicsLoader.item.scaleYs(laneRow.height).map((y, at) => ({
                                               y: y, text: ["fff", "mf", "ppp"][at] }))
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
                                    font.italic: laneRow.kind === "dynamics"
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
                                    onAuditionRequested: midi => root.noteAuditionRequested(midi)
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
                                    height: parent.height
                                    axis: timeAxis
                                    document: root.document
                                    twin: tabLoader.item as NotesLaneView
                                    folded: root.notesFolded
                                    gridDenominator: root.notesGridDen
                                    dimInactiveVoices: root.dimInactiveVoices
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
                                        notesContextMenu.targetLane = notesView;
                                        notesContextMenu.overNote = onNote;
                                        notesContextMenu.fretted = fretted;
                                        notesContextMenu.canAddHere = canAddHere;
                                        notesContextMenu.popup(notesView, x, y);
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

                                objectName: "dynamicsLane"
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
                                    dynamicsContextMenu.targetLane = dynamicsView;
                                    dynamicsContextMenu.hasTarget = hasTarget;
                                    dynamicsContextMenu.currentDynamic = currentDynamic;
                                    dynamicsContextMenu.currentHairpin = currentHairpin;
                                    dynamicsContextMenu.onWedge = onWedge;
                                    dynamicsContextMenu.hasCustomVelocity = hasCustomVelocity;
                                    dynamicsContextMenu.popup(dynamicsView, x, y);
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
                                    mixContextMenu.targetLane = mixView;
                                    mixContextMenu.onPoint = onPoint;
                                    mixContextMenu.gradual = gradual;
                                    mixContextMenu.popup(mixView, x, y);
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
                                                         recordingSeconds) => {
                                    recordingContextMenu.targetLane = recordingView;
                                    recordingContextMenu.hasRecording = hasRecording;
                                    recordingContextMenu.measure = measure;
                                    recordingContextMenu.pinned = pinned;
                                    recordingContextMenu.recordingSeconds = recordingSeconds;
                                    recordingContextMenu.popup(recordingView, x, y);
                                }
                            }
                        }
                        // A folded lane is looked at, not edited: a click opens it.
                        MouseArea {
                            Accessible.ignored: true
                            x: root.rollHead
                            width: root.timeWidth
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
                readonly property real edge: Math.max(0, Math.min(root.timeWidth, (
                    (index === 0 ? root.loopFrom : root.loopTo) * root.cursorSpeed - timeAxis.start)
                    * timeAxis.pixelsPerSecond))

                x: root.rollHead + (index === 0 ? 0 : edge)
                width: index === 0 ? edge : root.timeWidth - edge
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
        height: root.rollMini ? root.height - root.topRoom - Theme.panelRow : slim ? root.slimLane : Theme.scaled(48)
        y: root.height - rollHint.height - height
        visible: root.rollShown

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
            width: root.timeWidth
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

        anchors.bottom: parent.bottom
        width: parent.width
        height: active ? Theme.scaled(26) : 0
        active: root.rollShown && root.height >= Theme.scaled(330)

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
    AppMenu {
        id: laneHeadMenu

        property var row: null

        function openFor(lane, item) {
            row = lane;
            popup(item, 0, Theme.scaled(22));
        }
        function hide(lane) {
            if (lane.removable && !lane.hasPoints)
                root.lanes.removeEffectLane(lane.lane);
            else
                root.lanes.show(lane.lane, false);
        }

        AppMenuItem {
            text: laneHeadMenu.row?.slim ? qsTr("Open") : qsTr("Fold to a line")
            onTriggered: {
                root.lastLane = laneHeadMenu.row.lane;
                rollState.fold(laneHeadMenu.row.lane, !laneHeadMenu.row.slim);
            }
        }
        AppMenuItem {
            text: qsTr("Hide")
            iconPath: Icons.close
            onTriggered: laneHeadMenu.hide(laneHeadMenu.row)
        }
    }

    // Where playback stands, over the ruler and the lanes.
    Rectangle {
        objectName: "lowerCursor"
        visible: root.rollShown && !root.rollMini && timeAxis.cursorShown
        x: root.rollHead + timeAxis.cursorX - 1
        y: rulerRow.y
        width: 2
        height: laneArea.y + laneArea.height - y
        color: Theme.beatInk
    }

    AppMenu {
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

    AppMenu {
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

    AppMenu {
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

    Sheet {
        id: recordingPopover

        property Item anchorItem: null

        objectName: "recordingPopover"
        parent: anchorItem ? anchorItem : root
        x: anchorItem ? anchorItem.width + 6 : 0
        y: anchorItem ? Math.min(0, anchorItem.height - height) : 0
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

    AppMenu {
        id: recordingContextMenu

        previewTitle: hasRecording ? root.recordingController?.recordingName ?? "" : qsTr("No recording attached")
        previewDetail: hasRecording ? qsTr("%1 s").arg(recordingSeconds.toFixed(2)) : ""
        previewIcon: Icons.sound

        property var targetLane: null
        property bool hasRecording: false
        property int measure: -1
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
                        recordingContextMenu.measure, recordingContextMenu.recordingSeconds);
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
                    root.recordingController.removeSyncPoint(recordingContextMenu.measure);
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
