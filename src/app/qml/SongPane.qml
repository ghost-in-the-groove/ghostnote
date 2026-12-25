// SPDX-License-Identifier: AGPL-3.0-or-later
// Two independent inspectors, each made on demand. Song: what
// the whole song is (title, artist, credits, tempo, signatures, length).
// Track: the track under the caret, in its own hue, with its name, its sound,
// how it is played, its strings, a way to its effects, and how its volume and
// pan change during the song (ADR-0495). Every change is one edit of the
// document, so Ctrl+Z takes it back.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Templates as T
import Ghostnote.App

Rectangle {
    id: root

    /// Has the keyboard when what had it in the panel goes (WindowKeyboard).
    readonly property Item keyboardRest: root

    required property ScoreDocument document

    signal closeRequested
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

    /// The width of the names before the fields.
    readonly property real labelWidth: 92

    /// Inspector kind, fixed by the host: 0 for Song, 1 for Track.
    property int tab: 0
    /// The Track tab has been shown, so it is made (and kept).
    property bool trackMade: false

    /// The track the Track tab shows: the caret's, which follows a click in
    /// the notation or the tablature and the command bar's track picker.
    readonly property int trackIndex: document.multiTrack ? document.caretTrack : document.track
    /// That track's row of the document's list, empty for none.
    readonly property var info: trackMade ? infoOf(trackIndex, document.visibleTrackCount) : {}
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
        if (!visible)
            finish();
    }

    // The heading of a group of fields, which hides or shows them.
    component GroupHeading: ColumnLayout {
        id: heading

        property string text
        property bool open: true
        property bool divided: true
        property bool marked: false

        Layout.fillWidth: true
        Layout.topMargin: divided ? 4 : 8
        spacing: 4

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            visible: heading.divided
            color: Theme.line
        }

        AbstractButton {
            id: headingButton

            Layout.fillWidth: true
            implicitHeight: 24
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.role: Accessible.Button
            Accessible.name: heading.text
            onClicked: heading.open = !heading.open

            background: Rectangle {
                radius: 4
                color: "transparent"
                border.width: headingButton.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }

            contentItem: Item {
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - (dot.visible ? 30 : 18)
                    text: heading.text
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: headingButton.hovered ? Theme.ink : Theme.inkSoft
                    elide: Text.ElideRight
                }
                Rectangle {
                    id: dot

                    anchors.right: chevron.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.accent
                    visible: !heading.open && heading.marked
                }
                Icon {
                    id: chevron

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    path: heading.open ? Icons.chevronDown : Icons.chevronRight
                    color: headingButton.hovered ? Theme.ink : Theme.inkSoft
                }
            }
        }
    }

    // The name before a field.
    component FieldLabel: PlainLabel {
        Layout.preferredWidth: root.labelWidth
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        elide: Text.ElideRight
    }

    // A named line of the credits.
    component CreditField: RowLayout {
        id: credit

        required property int line
        required property string name
        required property var credits

        Layout.fillWidth: true

        FieldLabel {
            text: credit.name
        }
        StoredField {
            Layout.preferredHeight: Theme.tool
            Layout.fillWidth: true
            stored: credit.credits[credit.line] ?? ""
            Accessible.name: credit.name
            onTextEdited: root.remember(text, (doc, track, value) => doc.setCredit(credit.line, value))
            onEditingFinished: root.finish()
        }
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

            sourceComponent: Flickable {
                contentWidth: width
                contentHeight: fields.implicitHeight + 16
                boundsBehavior: Flickable.StopAtBounds
                clip: true

                ScrollBar.vertical: Scroll {}

                ColumnLayout {
                    id: fields

                    readonly property var songCredits: root.document.credits
                    readonly property bool hasCredits: [1, 3, 4, 5, 6, 7, 8].some(
                                                           i => (songCredits[i] ?? "").length > 0)

                    x: 14
                    y: 2
                    width: Math.max(0, root.width - 29)
                    spacing: 6

                    GroupHeading {
                        id: songGroup

                        divided: false
                        text: qsTr("Song")
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: songGroup.open

                        FieldLabel {
                            text: qsTr("Title")
                        }
                        StoredField {
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            stored: root.document.songTitle
                            Accessible.name: qsTr("Title")
                            onTextEdited: root.remember(text, (doc, track, value) => doc.setSongTitle(value))
                            onEditingFinished: root.finish()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: songGroup.open

                        FieldLabel {
                            text: qsTr("Artist")
                        }
                        StoredField {
                            objectName: "songArtist"
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            stored: root.document.artist
                            Accessible.name: qsTr("Artist")
                            onTextEdited: root.remember(text, (doc, track, value) => doc.setArtist(value))
                            onEditingFinished: root.finish()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: songGroup.open

                        FieldLabel {
                            text: qsTr("Tempo")
                        }

                        TempoStepper {
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Tempo")
                            bpm: root.document.tempo
                            pattern: qsTr("♩ = %1")
                            onBpmModified: bpm => root.document.setTempo(bpm)
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: qsTr("Quarter notes per minute")
                        }
                    }

                    GroupHeading {
                        id: creditsGroup

                        objectName: "songCredits"
                        open: false
                        marked: fields.hasCredits
                        text: qsTr("Credits")
                    }

                    // The other lines of the credits (ADR-0059), in the order of
                    // ghostnote::core::Credit; the score shows the subtitle, the words
                    // and music and the copyright.
                    Repeater {
                        model: [
                            { line: 1, name: qsTr("Subtitle") },
                            { line: 3, name: qsTr("Album") },
                            { line: 4, name: qsTr("Words by") },
                            { line: 5, name: qsTr("Music by") },
                            { line: 6, name: qsTr("Copyright") },
                            { line: 7, name: qsTr("Transcribed by") }
                        ]

                        delegate: CreditField {
                            required property var modelData

                            visible: creditsGroup.open
                            line: modelData.line
                            name: modelData.name
                            credits: fields.songCredits
                        }
                    }

                    // The notes: several lines.
                    T.TextArea {
                        id: notes

                        /// As a Field's.
                        readonly property bool writesOnLeaving: true

                        objectName: "songNotes"
                        Layout.fillWidth: true
                        visible: creditsGroup.open
                        implicitHeight: Math.max(64, contentHeight + 16)
                        padding: 8
                        leftPadding: 9
                        rightPadding: 9
                        placeholderText: qsTr("Notes")
                        text: fields.songCredits[8] ?? ""
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        selectByMouse: true
                        hoverEnabled: true
                        font.pixelSize: Theme.fontBody
                        color: Theme.ink
                        selectionColor: Qt.alpha(Theme.accent, 0.4)
                        selectedTextColor: Theme.ink
                        placeholderTextColor: Theme.inkSoft
                        Accessible.name: qsTr("Notes")
                        // As a StoredField does.
                        Keys.onEscapePressed: event => {
                            text = Qt.binding(() => fields.songCredits[8] ?? "");
                            event.accepted = false;
                        }
                        onTextEdited: root.remember(text, (doc, track, value) => doc.setCredit(8, value))
                        onEditingFinished: root.finish()

                        Text {
                            x: notes.leftPadding
                            y: notes.topPadding
                            visible: notes.length === 0 && notes.preeditText.length === 0
                            text: notes.placeholderText
                            font: notes.font
                            color: notes.placeholderTextColor
                        }

                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: Theme.surface
                            border.width: notes.activeFocus ? 2 : 1
                            border.color: notes.activeFocus ? Theme.accentInk
                                                            : notes.hovered ? Theme.faint : Theme.line
                        }
                    }

                    GroupHeading {
                        id: measuresGroup

                        text: qsTr("Measures")
                    }

                    SignatureFields {
                        Layout.fillWidth: true
                        visible: measuresGroup.open
                        labelWidth: root.labelWidth
                        numerator: root.document.timeNumerator
                        denominator: root.document.timeDenominator
                        fifths: root.document.keyFifths
                        minor: root.document.keyMinor
                        onTimeChosen: (numerator, denominator) => root.document.setTimeSignature(
                                          numerator, denominator)
                        onKeyChosen: (fifths, minor) => root.document.setKeySignature(fifths, minor)
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: measuresGroup.open
                        text: qsTr("From the first measure until the next change.")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: measuresGroup.open

                        FieldLabel {
                            text: qsTr("Length")
                        }

                        Stepper {
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Length")
                            from: 1
                            to: 9999
                            value: root.document.measureCount
                            textFromValue: (value, locale) => qsTr("%n measure(s)", "", value)
                            onValueModified: root.document.setMeasureCount(value)
                        }
                    }

                    Item {
                        Layout.preferredHeight: 8
                    }
                }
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
                    readonly property bool plucked: (info.playingStyles ?? []).length > 0
                    /// What plays its sound: a library, or the synthesizer.
                    readonly property var source: root.playback && info.program >= 0
                        ? sourceWith([root.playback.soundFont, root.playback.guitarSfz, root.playback.bassSfz,
                                      root.playback.loadingSoundFont]) : ({})

                    // Asked again when any of the `banks` changes.
                    function sourceWith(banks: var): var {
                        return root.playback.instrumentSoundStatus(info.kind, info.program);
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
                    // (ADR-0206); a drum track plays the kit.
                    Section {
                        objectName: "trackSoundSection"
                        text: qsTr("Sound")
                        visible: trackPanel.info.program >= 0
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
