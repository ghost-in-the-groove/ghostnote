// SPDX-License-Identifier: AGPL-3.0-or-later
// Two independent inspectors, each made on demand. Song: what the whole song
// is, in SongDetails (ADR-0499).
// Track: the track under the caret, in its own hue, with its name, its sound,
// how it is played, its strings, a way to its effects, and how its volume and
// pan change during the song (ADR-0495). Every change is one edit of the
// document, so Ctrl+Z takes it back.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import Ghostnote.App

Rectangle {
    id: root

    /// Has the keyboard when what had it in the panel goes (WindowKeyboard).
    readonly property Item keyboardRest: root

    required property ScoreDocument document

    signal closeRequested
    /// The score is to go to a measure, or play some over and over (0-based),
    /// which the outline of the song asked for.
    signal measureRequested(int measure)
    signal sectionRequested(int first, int last)
    signal loopRequested(int first, int last)
    /// A change of a track's volume or pan, or its small lane, was chosen: the
    /// lower panel opens on that track and parameter (`measure` is 0-based, or
    /// -1 to leave the view where it stands).
    signal mixLaneRequested(int track, string parameter, int measure)
    /// The Effects button of the Track tab asked for the track's effects,
    /// which the lower panel shows.
    signal effectsRequested(int track)
    /// A door of the track's card was chosen: the effect with identifier
    /// `effectId` of the track's chain, or the control of the track's send to
    /// `bus` ("reverb" or "delay"); the lower panel shows it.
    signal effectOpenRequested(int track, int effectId)
    signal sendRequested(int track, string bus)
    /// The strokes the playing styles decide are to show in the score, or not.
    signal playedStrokesRequested(bool shown)
    /// The Track tab is to scroll to the strings, which openTuning() asks for.
    signal stringsWanted

    /// What the Track tab's sound is heard with; none, it has no Listen button.
    property AudioController playback: null

    /// The window's meters, which the card's gain reduction reads while it
    /// shows; none, it reads none.
    property MeterHub meters: null

    /// Inspector kind, fixed by the host: 0 for Song, 1 for Track.
    property int tab: 0
    /// The Track tab has been shown, so it is made (and kept).
    property bool trackMade: false

    /// The track the Track tab shows: the caret's, which follows a click in
    /// the notation or the tablature and the command bar's track picker.
    readonly property int trackIndex: document.multiTrack ? document.caretTrack : document.track
    /// That track's row of the document's list, empty for none.
    readonly property var info: trackMade ? infoOf(trackIndex, document.visibleTrackCount) : {}
    /// Puts the cursor in the track's name, once its tab is there and shows:
    /// a pane being opened takes no keyboard yet.
    property bool renaming: false
    function renameTrack() {
        renaming = true;
        Qt.callLater(rename);
    }
    function rename() {
        if (!renaming || !visible || !trackTab.item)
            return;
        renaming = false;
        trackTab.item.rename();
    }
    // Visibility can change without an edit or a move of the caret, so how many
    // tracks show is handed over: the row is read again with it.
    function infoOf(track, shown) {
        return document.tracks[track] ?? {};
    }
    /// How many tracks the song has.
    readonly property int trackCount: trackMade ? document.tracks.length : 0

    /// Shows the strings of `track` in the Track tab, which shows that track.
    function openTuning(track: int) {
        document.focusTrack(track);
        tab = 1;
        stringsWanted();
    }

    onTabChanged: {
        if (tab === 1)
            trackMade = true;
    }
    onTrackIndexChanged: {
        if (tab === 1)
            finish();
    }

    color: Theme.bar

    // A tab or caret switch can rebind text before editingFinished. Keep only
    // the field being typed and finish it against its original document.
    property ScoreDocument editOwner: null
    property int editTrack: -1
    property int editCount: 0
    property string editText
    property var applyEdit: null

    function remember(value: string, write: var) {
        editOwner = document;
        editTrack = trackIndex;
        editCount = trackCount;
        editText = value;
        applyEdit = write;
    }

    function finish() {
        const write = applyEdit;
        applyEdit = null;
        if (write && editOwner && (tab === 0 || editOwner.tracks.length === editCount))
            write(editOwner, editTrack, editText);
        editOwner = null;
        editText = "";
    }

    // The field with the keyboard has given up what was typed in it.
    Keys.onEscapePressed: event => {
        applyEdit = null;
        event.accepted = false;
    }
    onDocumentChanged: finish()
    onVisibleChanged: {
        if (visible)
            Qt.callLater(rename);
        else
            finish();
    }

    // How a track's volume or pan changes during the song (ADR-0193): the
    // written song from left to right and the value as a line in the track's
    // hue (volume up from the bottom, pan up for left), with a dot at each
    // change. A click on a dot takes the caret to its change.
    component MixLane: Item {
        id: lane

        /// The document's lane (ScoreDocument::tracks()' "mixLane"): "line"
        /// and "dots", as shares of the lane.
        required property var drawn
        required property string parameter
        required property color hue
        required property int track

        /// What a dot says under the pointer.
        function describe(dot: var): string {
            const percent = Math.round(Math.abs(dot.value) * 100);
            const said = lane.parameter === "volume"
                       ? qsTr("Measure %1: volume %2 %").arg(dot.measure).arg(percent)
                       : percent === 0 ? qsTr("Measure %1: pan centre").arg(dot.measure)
                                       : dot.value < 0
                                         ? qsTr("Measure %1: pan %2 % left").arg(dot.measure).arg(percent)
                                         : qsTr("Measure %1: pan %2 % right").arg(dot.measure).arg(percent);
            return dot.gradual ? qsTr("%1, moving on to the next change").arg(said) : said;
        }

        implicitHeight: 18

        PlainLabel {
            id: laneName

            width: 58
            anchors.verticalCenter: parent.verticalCenter
            text: lane.parameter === "volume" ? qsTr("Volume") : qsTr("Pan")
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            elide: Text.ElideRight
        }

        Rectangle {
            id: groove

            readonly property real inner: height - 4

            x: laneName.width + 4
            width: parent.width - x
            height: parent.height
            radius: 3
            color: Qt.alpha(lane.hue, Theme.dark ? 0.1 : 0.07)

            MouseArea {
                anchors.fill: parent
                Accessible.ignored: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.mixLaneRequested(lane.track, lane.parameter, -1)
            }

            Shape {
                anchors.fill: parent
                preferredRendererType: Shape.CurveRenderer

                ShapePath {
                    strokeColor: lane.hue
                    strokeWidth: 1.5
                    fillColor: "transparent"
                    joinStyle: ShapePath.RoundJoin

                    PathPolyline {
                        path: (lane.drawn.line ?? []).map(p => Qt.point(p.x * groove.width,
                                                                        2 + p.y * groove.inner))
                    }
                }
            }

            Repeater {
                model: lane.drawn.dots ?? []

                // A dot, with room round it for the pointer.
                delegate: Item {
                    id: dot

                    required property var modelData

                    function go() {
                        root.document.caretToMixChange(lane.track, dot.modelData.index);
                        root.mixLaneRequested(lane.track, lane.parameter,
                                              dot.modelData.measure - 1);
                    }

                    objectName: "mixDot"
                    x: modelData.x * groove.width - width / 2
                    y: 2 + modelData.y * groove.inner - height / 2
                    width: 20
                    height: 20
                    // Tab reaches each change, and Space or Enter takes the
                    // caret to it (ADR-0235).
                    activeFocusOnTab: true
                    Keys.onSpacePressed: go()
                    Keys.onReturnPressed: go()
                    Keys.onEnterPressed: go()
                    Accessible.role: Accessible.Button
                    Accessible.name: lane.describe(modelData)
                    ToolTip.visible: dotPointer.containsMouse || activeFocus
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: lane.describe(modelData)

                    Rectangle {
                        anchors.centerIn: parent
                        width: dotPointer.containsMouse || dot.activeFocus ? 9 : 7
                        height: width
                        radius: width / 2
                        color: lane.hue
                        border.width: dot.activeFocus ? 2 : 1
                        border.color: dot.activeFocus ? Theme.accentInk : Theme.bar
                    }
                    MouseArea {
                        id: dotPointer

                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        Accessible.ignored: true
                        onClicked: dot.go()
                    }
                }
            }
        }
    }

    // A name over a hairline, to set one section off from the next, and what
    // the section has at the right of its name.
    component Section: ColumnLayout {
        property string text
        default property alias tools: tools.data

        Layout.fillWidth: true
        Layout.topMargin: 6
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Theme.scaled(30)
            spacing: 6

            PlainLabel {
                Layout.fillWidth: true
                text: parent.parent.text
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.inkSoft
                elide: Text.ElideRight
                Accessible.role: Accessible.Heading
            }
            RowLayout {
                id: tools

                spacing: 4
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 6
            Layout.preferredHeight: 40

            PlainLabel {
                Layout.fillWidth: true
                text: PanelNames.title(root.tab === 1 ? "track" : "song")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }

            IconButton {
                id: menuButton

                objectName: "trackMenuButton"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                visible: root.tab === 1
                iconPath: Icons.more
                tip: qsTr("What this track can do")
                onClicked: trackTab.item?.openMenu(menuButton)
            }
            IconButton {
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                keys: KeyMap.labels[PanelNames.command(root.tab === 1 ? "track" : "song")] ?? ""
                onClicked: root.closeRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: root.tab === 0
            visible: active

            sourceComponent: SongDetails {
                objectName: "songDetails"
                document: root.document
                onTyped: (text, write) => root.remember(text, write)
                onFinished: root.finish()
                onMeasureRequested: measure => root.measureRequested(measure)
                onSectionRequested: (first, last) => root.sectionRequested(first, last)
                onLoopRequested: (first, last) => root.loopRequested(first, last)
            }
        }

        // The Track tab: the track under the caret, in sections one under
        // another (name, sound, playing style, strings, effects, changes), made
        // the first time it shows and kept (START-1).
        Loader {
            id: trackTab

            objectName: "trackTab"
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: root.trackMade
            visible: root.tab === 1

            sourceComponent: Flickable {
                id: trackFlick

                function rename() {
                    trackPanel.rename();
                }
                function openMenu(under: Item) {
                    trackMenu.made().track = root.trackIndex;
                    trackMenu.popup(under, 0, under.height + 4);
                }

                LaterMenu {
                    id: trackMenu

                    sourceComponent: TrackRowMenu {
                        objectName: "trackPaneMenu"
                        document: root.document
                        onRenameRequested: trackPanel.rename()
                        onLaneRequested: (track, parameter) => root.mixLaneRequested(track, parameter, -1)
                    }
                }

                // One menu of sounds: the Track tab's button sets its track.
                ProgramMenu {
                    id: programMenu

                    objectName: "programMenu"
                    document: root.document
                }

                LaterMenu {
                    id: trackColours

                    sourceComponent: TrackColourPopup {
                        document: root.document
                    }
                }

                contentWidth: width
                contentHeight: trackPanel.implicitHeight + 16
                boundsBehavior: Flickable.StopAtBounds
                clip: true

                ScrollBar.vertical: Scroll {
                    id: trackBar
                }

                ColumnLayout {
                    id: trackPanel

                    objectName: "trackPanel"

                    readonly property var info: root.info
                    readonly property int index: root.trackIndex
                    /// Its name; the field follows it as it changes (an undo
                    /// included), even while the field has the keyboard.
                    readonly property string name: info.name ?? ""
                    /// The track's hue, the same wherever it shows.
                    readonly property color hue: Theme.trackHue(Math.max(0, index))
                    /// How its volume and pan change during the song, and
                    /// which of them do (ADR-0193).
                    readonly property var lanes: info.mixLane ?? ({})
                    readonly property var changing: ["volume", "pan"].filter(p => lanes[p] !== undefined)
                    readonly property bool drums: info.kind === "percussion"
                    readonly property bool plucked: (info.playingStyles ?? []).length > 0
                    /// What plays its sound: a library, or the synthesizer.
                    readonly property var source: root.playback && info.kind !== undefined
                        ? sourceWith([root.playback.soundFont, root.playback.guitarSfz, root.playback.bassSfz, root.playback.drumSfz,
                                      root.playback.loadingSoundFont]) : ({})

                    // Asked again when any of the `banks` changes.
                    function sourceWith(banks: var): var {
                        return root.playback.instrumentSoundStatus(info.kind, info.program);
                    }

                    /// Whether it has two sides to hear, by its sound or its rig.
                    readonly property bool stereo: root.playback && info.kind !== undefined
                        ? stereoWith([source, info]) : false

                    // Asked again when `what` it plays changes.
                    function stereoWith(what: var): bool {
                        return root.playback.trackInStereo(index);
                    }

                    /// Puts the cursor in the name to type another.
                    function rename() {
                        nameField.forceActiveFocus();
                        nameField.selectAll();
                    }

                    x: 14
                    y: 2
                    width: Math.max(0, root.width - 29)
                    spacing: 6
                    visible: index >= 0
                    onNameChanged: nameField.text = name
                    onIndexChanged: nameField.text = name
                    Connections {
                        target: root
                        function onDocumentChanged() { nameField.text = trackPanel.name; }
                        // Once the fields of that track have their places.
                        function onStringsWanted() { Qt.callLater(() => trackBar.show(tuning)); }
                    }

                    // Its name, in its hue, and whether the score shows it.
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        spacing: 9
                        opacity: trackPanel.info.audible === false ? 0.45 : 1.0

                        TrackTile {
                            id: trackTile

                            objectName: "trackColourTile"
                            Layout.alignment: Qt.AlignTop
                            size: 44
                            hue: trackPanel.hue
                            iconPath: Icons.instrument(trackPanel.info.icon ?? "")
                            trackName: trackPanel.info.name ?? ""
                            onClicked: trackColours.made().openFor(trackPanel.index, trackTile)
                            Keys.onMenuPressed: trackColours.made().openFor(trackPanel.index, trackTile)
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: trackColours.made().openFor(trackPanel.index, trackTile)
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            StoredField {
                                Layout.preferredHeight: Theme.tool
                                id: nameField

                                objectName: "trackNameField"
                                focusTint: trackPanel.hue
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Track name")
                                onTextEdited: root.remember(text, (doc, track, value) => doc.setTrackName(track, value))
                                onEditingFinished: root.finish()
                                stored: trackPanel.name
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                PlainLabel {
                                    text: qsTr("Short name")
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.inkSoft
                                }
                                StoredField {
                                    objectName: "trackShortNameField"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 42
                                    Layout.preferredHeight: Theme.toolSmall
                                    Accessible.name: qsTr("Short name")
                                    focusTint: trackPanel.hue
                                    stored: trackPanel.info.shortName ?? ""
                                    placeholderText: MixerStyle.abbreviate(trackPanel.name)
                                    onEditingFinished: {
                                        if (text !== stored)
                                            root.document.setTrackName(trackPanel.index, text, true);
                                    }
                                }
                            }
                        }
                    }

                    // How it sounds: the General MIDI program it plays
                    // (ADR-0206); a drum track plays the kit, which is named when
                    // it is a library (ADR-0507).
                    Section {
                        objectName: "trackSoundSection"
                        text: qsTr("Sound")
                        visible: trackPanel.info.program >= 0 || trackPanel.source.takes === true

                        PlainLabel {
                            objectName: "trackKitSource"
                            Layout.maximumWidth: Theme.scaled(180)
                            visible: trackPanel.info.program < 0
                            text: trackPanel.source.sourceName ?? ""
                            font.pixelSize: Theme.fontBody
                            color: Theme.ink
                            elide: Text.ElideRight
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: trackPanel.info.program >= 0
                        spacing: 6

                        IconButton {
                            objectName: "trackListenButton"
                            implicitWidth: Theme.scaled(38)
                            implicitHeight: Theme.scaled(38)
                            visible: root.playback !== null
                            enabled: !root.playback?.playingSong
                            iconPath: root.playback?.instrumentAuditioning ? Icons.stop : Icons.play
                            tip: root.playback?.instrumentAuditioning ? qsTr("Stop") : qsTr("Listen")
                            onClicked: {
                                if (root.playback.instrumentAuditioning)
                                    root.playback.stopInstrumentAudition();
                                else
                                    root.playback.auditionSongTrack(trackPanel.index);
                            }
                        }
                        AbstractButton {
                            id: soundButton

                            objectName: "trackSoundButton"
                            Layout.fillWidth: true
                            implicitHeight: Theme.scaled(42)
                            hoverEnabled: true
                            focusPolicy: Qt.TabFocus
                            text: trackPanel.info.sound ?? ""
                            Accessible.role: Accessible.ButtonMenu
                            Accessible.name: qsTr("Sound: %1").arg(text)
                            onClicked: {
                                programMenu.track = trackPanel.index;
                                programMenu.popup(soundButton, 0, soundButton.height + 4);
                            }

                            HoverHandler {
                                cursorShape: Qt.PointingHandCursor
                            }
                            background: Rectangle {
                                radius: Theme.radiusSmall
                                color: soundButton.down ? Theme.pressed : soundButton.hovered ? Theme.hover : "transparent"
                                border.width: soundButton.visualFocus ? 2 : 1
                                border.color: soundButton.visualFocus ? Theme.accentInk : Theme.line
                            }
                            contentItem: Item {
                                Column {
                                    x: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: soundChevron.x - x - 4

                                    PlainLabel {
                                        width: parent.width
                                        text: soundButton.text
                                        font.pixelSize: Theme.fontBody
                                        color: Theme.ink
                                        elide: Text.ElideRight
                                    }
                                    PlainLabel {
                                        objectName: "trackSoundSource"
                                        width: parent.width
                                        visible: text.length > 0
                                        text: trackPanel.source.sourceName ?? ""
                                        font.pixelSize: Theme.fontCaption
                                        color: Theme.inkSoft
                                        elide: Text.ElideRight
                                    }
                                }
                                Icon {
                                    id: soundChevron

                                    anchors.verticalCenter: parent.verticalCenter
                                    x: parent.width - width - 8
                                    width: 14
                                    height: 14
                                    path: Icons.chevronDown
                                    color: Theme.inkSoft
                                }
                            }
                        }
                    }

                    // Its two sides, or one of both (ADR-0020). In mono it can always go back.
                    SwitchRow {
                        objectName: "trackStereo"
                        Layout.fillWidth: true
                        visible: trackPanel.stereo || trackPanel.info.mono === true
                        text: qsTr("Stereo")
                        explained: on ? qsTr("Its two sides are heard apart, left and right.")
                                      : qsTr("In mono: its two sides are heard as one, where its pan puts it.")
                        on: trackPanel.info.mono !== true
                        onTurned: on => root.document.setMono(trackPanel.index, !on)
                    }

                    // A library alone has takes to go round (ADR-0495).
                    SwitchRow {
                        objectName: "trackVariedTakes"
                        Layout.fillWidth: true
                        visible: trackPanel.source.takes === true
                        text: qsTr("Vary repeated notes")
                        explained: on ? qsTr("Goes round the takes and changes each a little, as a hand does.")
                                      : qsTr("The same note always sounds the same.")
                        on: trackPanel.info.variedTakes !== false
                        onTurned: on => root.document.setVariedTakes(trackPanel.index, on)
                    }

                    // Two tracks on one part as two players (ADR-0495).
                    SwitchRow {
                        objectName: "trackDoubled"
                        Layout.fillWidth: true
                        visible: trackPanel.source.takes === true && trackPanel.info.variedTakes !== false
                        text: qsTr("Doubled track")
                        explained: on ? qsTr("Plays other takes than a track with the same part: they sound as two players.")
                                      : qsTr("With another track on the same part and sound, both sound as one player.")
                        on: trackPanel.info.doubled === true
                        onTurned: on => root.document.setDoubled(trackPanel.index, on)
                    }

                    // Time and force as a person gives them (ADR-0513).
                    SwitchRow {
                        objectName: "trackHumanTouch"
                        Layout.fillWidth: true
                        visible: trackPanel.info.hasPlayer === true
                        text: qsTr("Human touch")
                        explained: on ? qsTr("Time, force and vibrato vary a little, as when a person plays. What the score marks stays.")
                                      : qsTr("Every note sounds just as it is written.")
                        on: trackPanel.info.humanTouch === true
                        onTurned: on => root.document.setHumanTouch(trackPanel.index, on)
                    }

                    // The articulations the score leaves to the player (ADR-0514).
                    SwitchRow {
                        objectName: "trackSmartArticulations"
                        Layout.fillWidth: true
                        visible: trackPanel.info.choosesArticulations === true
                        text: qsTr("Smart articulations")
                        explained: !on ? qsTr("Only what the score says.")
                                   : trackPanel.drums ? qsTr("Chooses where each drum is struck, as a drummer does: the hi-hat on its edge on the beat and with the tip between.")
                                   : qsTr("Shakes the long notes left plain, as a guitarist does.")
                        on: trackPanel.info.smartArticulations === true
                        onTurned: on => root.document.setSmartArticulations(trackPanel.index, on)
                    }

                    // How its strings are plucked where nothing is written, and
                    // whether the score says so (ADR-0495).
                    Section {
                        objectName: "trackStyleSection"
                        text: qsTr("How it is played")
                        visible: trackPanel.plucked

                        IconButton {
                            objectName: "playedStrokesButton"
                            implicitWidth: Theme.toolSmall
                            implicitHeight: Theme.toolSmall
                            padding: 4
                            iconPath: Icons.eye
                            tip: qsTr("Show in the score the strokes the style decides")
                            checked: root.document.playedStrokes
                            Accessible.checkable: true
                            Accessible.checked: checked
                            onClicked: root.playedStrokesRequested(!root.document.playedStrokes)
                        }
                    }
                    PlayingStyleFields {
                        objectName: "playingStyleFields"
                        Layout.fillWidth: true
                        visible: trackPanel.plucked
                        document: root.document
                        track: trackPanel.index
                        info: trackPanel.info
                    }

                    // Its strings and a capo bar.
                    Section {
                        text: qsTr("Strings")
                        visible: trackPanel.info.fretted === true

                        TuningPicker {
                            objectName: "trackTuningPicker"
                            Layout.maximumWidth: trackPanel.width - Theme.scaled(70)
                            implicitHeight: Theme.toolSmall
                            presets: root.document.tuningPresets
                            family: trackPanel.info.tuningFamily ?? ""
                            preset: trackPanel.info.tuningPreset ?? ""
                            notes: trackPanel.info.tuning ?? ""
                            onSelected: notes => tuning.apply(notes, tuning.capo)
                        }
                    }
                    TuningFields {
                        id: tuning

                        objectName: "tuningFields"
                        Layout.fillWidth: true
                        visible: trackPanel.info.fretted === true
                        document: root.document
                        track: trackPanel.index
                        info: trackPanel.info
                    }

                    // Its effects, in the lower panel.
                    Section {
                        text: qsTr("Effects")

                        TextButton {
                            objectName: "trackEffectsButton"
                            implicitHeight: Theme.toolSmall
                            text: qsTr("Open")
                            Accessible.name: qsTr("Open the effects of this track")
                            onClicked: root.effectsRequested(trackPanel.index)
                        }
                    }
                    // Its equalisers' curve, its gain reduction and its sends,
                    // each a door to the Effects tab (ADR-0413).
                    TrackCard {
                        objectName: "trackCard"
                        Layout.fillWidth: true
                        document: root.document
                        track: trackPanel.index
                        hue: trackPanel.hue
                        meters: root.meters
                        open: root.visible && root.tab === 1
                        onEffectRequested: effectId => root.effectOpenRequested(trackPanel.index, effectId)
                        onSendRequested: bus => root.sendRequested(trackPanel.index, bus)
                    }

                    // How the volume and pan change during the song: only on
                    // a track whose do (ADR-0193).
                    Section {
                        text: qsTr("Changes during the song")
                        visible: trackPanel.changing.length > 0
                    }
                    Column {
                        id: mixLanes

                        Layout.fillWidth: true
                        visible: trackPanel.changing.length > 0
                        spacing: 4

                        Repeater {
                            model: trackPanel.changing

                            delegate: MixLane {
                                required property string modelData

                                width: mixLanes.width
                                drawn: trackPanel.lanes[modelData]
                                parameter: modelData
                                hue: trackPanel.hue
                                track: trackPanel.index
                            }
                        }
                    }

                    Item {
                        Layout.preferredHeight: 8
                    }
                }
            }
        }
    }

    Rectangle {
        width: 1
        height: parent.height
        color: Theme.line
    }
}
