// SPDX-License-Identifier: AGPL-3.0-or-later
// Two independent inspectors, each made on demand. Song: what
// the whole song is (title, artist, credits, tempo, signatures, length).
// Track: the track under the caret, in its own hue, with its name, its sound,
// its tuning, its mix, how its volume and pan change during the song, and a
// way to its effects. Every change is one edit of the document, so Ctrl+Z
// takes it back.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Templates as T
import Ghostnote.App

Rectangle {
    id: root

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
    readonly property var info: {
        if (!trackMade)
            return {};
        // Visibility can change without an edit or a move of the caret.
        void document.visibleTrackCount;
        return document.tracks[trackIndex] ?? {};
    }
    /// How many tracks the song has.
    readonly property int trackCount: trackMade ? document.tracks.length : 0

    /// The track whose tuning shows in the Track tab, -1 for none.
    property int tuningTrack: -1

    /// Shows the tuning of `track` in the Track tab, which shows that track.
    function openTuning(track: int) {
        document.focusTrack(track);
        tab = 1;
        tuningTrack = track;
    }

    onTabChanged: {
        if (tab === 1)
            trackMade = true;
    }
    onTrackIndexChanged: {
        if (tab === 1)
            finish();
        if (tuningTrack !== trackIndex)
            tuningTrack = -1;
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

    onDocumentChanged: {
        finish();
        tuningTrack = -1;
    }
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
                Label {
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
    component FieldLabel: Label {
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
        Field {
            Layout.preferredHeight: Theme.tool
            Layout.fillWidth: true
            text: credit.credits[credit.line] ?? ""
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

        Label {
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

    // Mute or solo: a letter, lit in its colour when on.
    component MixToggle: AbstractButton {
        id: toggle

        property string tip
        property color tint

        implicitWidth: Theme.toolSmall
        implicitHeight: Theme.toolSmall
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.CheckBox
        Accessible.name: tip
        Accessible.checked: checked
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip

        background: Rectangle {
            radius: Theme.radiusSmall - 1
            color: toggle.checked ? toggle.tint : toggle.hovered ? Theme.pressed : Theme.hover
            border.width: toggle.visualFocus ? 2 : 0
            border.color: toggle.tint
        }
        contentItem: Label {
            text: toggle.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontCaption
            font.weight: Font.Bold
            color: toggle.checked ? Theme.tintText : Theme.ink
        }
    }

    // A name over a hairline, to set one section off from the next.
    component Section: ColumnLayout {
        property string text

        Layout.fillWidth: true
        Layout.topMargin: 6
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }
        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            verticalAlignment: Text.AlignVCenter
            text: parent.text
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.inkSoft
            Accessible.role: Accessible.Heading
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

            Label {
                Layout.fillWidth: true
                text: PanelNames.title(root.tab === 1 ? "track" : "song")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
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
                        Field {
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            text: root.document.songTitle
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
                        Field {
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            text: root.document.artist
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

                        Stepper {
                            Layout.preferredHeight: Theme.tool
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Tempo")
                            from: 10
                            to: 999
                            value: root.document.tempo
                            textFromValue: (value, locale) => qsTr("♩ = %1").arg(value)
                            valueFromText: (text, locale) => parseInt(text.replace(/[^0-9]/g, ""))
                            onValueModified: root.document.setTempo(value)
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: qsTr("Quarter notes per minute")
                        }
                    }

                    GroupHeading {
                        id: creditsGroup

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
                            valueFromText: (text, locale) => parseInt(text.replace(/[^0-9]/g, ""))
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
        // another (name, sound, tuning, mix, effects), made the first time it
        // shows and kept (START-1).
        Loader {
            id: trackTab

            objectName: "trackTab"
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: root.trackMade
            visible: root.tab === 1

            sourceComponent: Flickable {
                id: trackFlick

                // One menu of sounds: the Track tab's button sets its track.
                ProgramMenu {
                    id: programMenu

                    objectName: "programMenu"
                    document: root.document
                }

                TrackColourPopup {
                    id: trackColours

                    document: root.document
                }

                contentWidth: width
                contentHeight: trackPanel.implicitHeight + 16
                boundsBehavior: Flickable.StopAtBounds
                clip: true

                ScrollBar.vertical: Scroll {}

                /// Scrolls so that all of `item` shows.
                function reveal(item: Item) {
                    const top = item.mapToItem(trackFlick.contentItem, 0, 0).y;
                    const bottom = top + item.height + 12;
                    if (bottom > contentY + height) {
                        contentY = Math.min(top - 12, bottom - height);
                    } else if (top < contentY) {
                        contentY = Math.max(0, top - 12);
                    }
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
                    readonly property bool tuningOpen: root.tuningTrack === index && info.fretted === true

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
                            onClicked: trackColours.openFor(trackPanel.index, trackTile)
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Field {
                                Layout.preferredHeight: Theme.tool
                                id: nameField

                                objectName: "trackNameField"
                                focusTint: trackPanel.hue
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Track name")
                                onTextEdited: root.remember(text, (doc, track, value) => doc.setTrackName(track, value))
                                onEditingFinished: root.finish()
                                text: trackPanel.name
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                PlainLabel {
                                    text: qsTr("Short name")
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.inkSoft
                                }
                                Field {
                                    objectName: "trackShortNameField"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 42
                                    Layout.preferredHeight: Theme.toolSmall
                                    Accessible.name: qsTr("Short name")
                                    focusTint: trackPanel.hue
                                    text: trackPanel.info.shortName ?? ""
                                    placeholderText: MixerStyle.abbreviate(trackPanel.name)
                                    onEditingFinished: {
                                        if (text !== (trackPanel.info.shortName ?? ""))
                                            root.document.setTrackName(trackPanel.index, text, true);
                                    }
                                }
                            }
                            PlainLabel {
                                Layout.fillWidth: true
                                text: trackPanel.info.detail ?? ""
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                                elide: Text.ElideRight
                            }
                        }

                        // Visibility in the score, separate from Mute/Solo.
                        IconButton {
                            objectName: "songTrackVisibleButton"
                            implicitWidth: Theme.toolSmall
                            implicitHeight: Theme.toolSmall
                            padding: 5
                            visible: root.trackCount > 1
                            enabled: !trackPanel.info.visible || trackPanel.info.canHide === true
                            iconPath: trackPanel.info.visible ? Icons.eye : Icons.eyeOff
                            tip: trackPanel.info.visible
                                 ? (trackPanel.info.canHide ? qsTr("Hide from score")
                                                            : qsTr("At least one track stays shown"))
                                 : qsTr("Show in score")
                            onClicked: root.document.toggleTrackVisible(trackPanel.index)
                        }
                    }

                    // Mute, solo, volume and pan (ADR-0039). Playback hears a
                    // fader while it moves; letting go keeps it as one undo
                    // step.
                    Section {
                        text: qsTr("Mix")
                    }
                    RowLayout {
                        id: mixRow

                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        spacing: 6

                        MixToggle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            text: qsTr("M", "mute") + "  " + tip
                            tip: qsTr("Mute")
                            checked: trackPanel.info.mute === true
                            tint: Theme.danger
                            onClicked: root.document.setTrackMix(trackPanel.index, volume.value, pan.value,
                                                                 !trackPanel.info.mute, trackPanel.info.solo)
                        }
                        MixToggle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            text: qsTr("S", "solo") + "  " + tip
                            tip: qsTr("Solo")
                            checked: trackPanel.info.solo === true
                            tint: Theme.solo
                            onClicked: root.document.setTrackMix(trackPanel.index, volume.value, pan.value,
                                                                 trackPanel.info.mute, !trackPanel.info.solo)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            RowLayout {
                                Layout.fillWidth: true
                                PlainLabel {
                                    Layout.fillWidth: true
                                    text: qsTr("Volume")
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.inkSoft
                                }
                                MixValue {
                                    objectName: "songVolumeValue"
                                    Layout.preferredWidth: 44
                                    Layout.preferredHeight: 22
                                    tint: trackPanel.hue
                                    value: volume.value
                                    onCommit: v => volume.commitStep(v)
                                    onMenuRequested: volume.openMenu()
                                }
                            }
                            TrackMeterFader {
                                id: volume

                                objectName: "songTrackVolume"
                                Layout.fillWidth: true
                                Layout.minimumWidth: 60
                                Layout.preferredHeight: implicitHeight
                                tint: trackPanel.hue
                                stored: trackPanel.info.volume ?? 0.8
                                hub: root.meters
                                point: trackPanel.index >= 0 ? "track:" + trackPanel.index : ""
                                active: root.visible && root.tab === 1
                                        && trackPanel.index >= 0
                                        && trackPanel.info.mute !== true
                                        && trackPanel.info.audible !== false
                                popupObjectName: "songTrackVolumePopup"
                                percentObjectName: "songTrackVolumePercent"
                                // With changes during the song, it is the start.
                                tip: trackPanel.changing.length > 0
                                     ? qsTr("Volume at the start %1 %").arg(Math.round(value * 100))
                                     : qsTr("Volume %1 %").arg(Math.round(value * 100))
                                onPreview: v => root.document.previewTrackMix(trackPanel.index, v, pan.value)
                                onCommit: v => root.document.setTrackMix(trackPanel.index, v, pan.value,
                                                                          trackPanel.info.mute, trackPanel.info.solo)
                            }
                        }
                        Rectangle {
                            Layout.preferredWidth: 1
                            Layout.preferredHeight: 38
                            color: Theme.line
                        }
                        PanDial {
                            id: pan

                            objectName: "songTrackPan"
                            Layout.preferredWidth: design === 3 ? 52 : 30
                            Layout.preferredHeight: 30
                            tint: trackPanel.hue
                            stored: trackPanel.info.pan ?? 0
                            tip: (trackPanel.changing.length > 0 ? qsTr("At the start: %1") : "%1").arg(
                                     value < -0.005 ? qsTr("Pan %1 % left").arg(Math.round(-value * 100))
                                                    : value > 0.005 ? qsTr("Pan %1 % right").arg(Math.round(value * 100))
                                                                    : qsTr("Pan centre"))
                            onPreview: v => root.document.previewTrackMix(trackPanel.index, volume.value, v)
                            onCommit: v => root.document.setTrackMix(trackPanel.index, volume.value, v,
                                                                  trackPanel.info.mute, trackPanel.info.solo)
                        }
                        ColumnLayout {
                            spacing: 1
                            PlainLabel {
                                text: qsTr("Pan")
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                            }
                            MixValue {
                                objectName: "songPanValue"
                                visible: MixerStyle.showPanValue
                                pan: true
                                tint: trackPanel.hue
                                value: pan.value
                                Layout.preferredWidth: 36
                                Layout.preferredHeight: 24
                                onCommit: v => pan.commit(v)
                                onMenuRequested: pan.openMenu()
                            }
                        }
                    }

                    // How the volume and pan change during the song: only on
                    // a track whose do (ADR-0193).
                    Column {
                        id: mixLanes

                        Layout.fillWidth: true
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

                    // How the score draws it (ADR-0418): notation,
                    // tablature or both, each switched on its own and one
                    // always on. A track without a tuning shows notation.
                    Section {
                        objectName: "trackViewSection"
                        text: qsTr("Shown as")
                        visible: trackPanel.info.fretted === true
                    }
                    RowLayout {
                        id: viewRow

                        // The track's view, read again when any view changes.
                        readonly property int view: {
                            void root.document.view;
                            void root.document.mixedViews;
                            return root.document.trackView(trackPanel.index);
                        }
                        readonly property bool notation: view !== ScoreDocument.Tablature
                        readonly property bool tablature: view !== ScoreDocument.Standard

                        Layout.fillWidth: true
                        visible: trackPanel.info.fretted === true
                        spacing: 6

                        // The two switches share one well, as a segmented
                        // control's choices do, but each turns on and off on
                        // its own; the one left on stays.
                        Rectangle {
                            implicitWidth: viewSwitches.implicitWidth + 4
                            implicitHeight: viewSwitches.implicitHeight + 4
                            radius: Theme.radiusSmall
                            color: Theme.hover

                            Row {
                                id: viewSwitches

                                anchors.centerIn: parent
                                spacing: 2

                                IconButton {
                                    objectName: "trackNotationButton"
                                    implicitWidth: Theme.toolSmall
                                    implicitHeight: Theme.toolSmall
                                    padding: (Theme.toolSmall - Theme.icon) / 2
                                    iconPath: Icons.notation
                                    checked: viewRow.notation
                                    tip: viewRow.notation && !viewRow.tablature
                                         ? qsTr("Notation: at least one stays shown") : qsTr("Notation")
                                    Accessible.role: Accessible.CheckBox
                                    Accessible.name: qsTr("Notation")
                                    Accessible.checkable: true
                                    Accessible.checked: viewRow.notation
                                    onClicked: {
                                        if (viewRow.notation && !viewRow.tablature)
                                            return;
                                        root.document.setTrackView(trackPanel.index,
                                                                   viewRow.notation ? ScoreDocument.Tablature
                                                                                    : ScoreDocument.Both);
                                    }
                                }
                                IconButton {
                                    objectName: "trackTablatureButton"
                                    implicitWidth: Theme.toolSmall
                                    implicitHeight: Theme.toolSmall
                                    padding: (Theme.toolSmall - Theme.icon) / 2
                                    iconPath: Icons.tablature
                                    checked: viewRow.tablature
                                    tip: viewRow.tablature && !viewRow.notation
                                         ? qsTr("Tablature: at least one stays shown") : qsTr("Tablature")
                                    Accessible.role: Accessible.CheckBox
                                    Accessible.name: qsTr("Tablature")
                                    Accessible.checkable: true
                                    Accessible.checked: viewRow.tablature
                                    onClicked: {
                                        if (viewRow.tablature && !viewRow.notation)
                                            return;
                                        root.document.setTrackView(trackPanel.index,
                                                                   viewRow.tablature ? ScoreDocument.Standard
                                                                                     : ScoreDocument.Both);
                                    }
                                }
                            }
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                        IconButton {
                            objectName: "trackTabRhythmControl"
                            visible: trackPanel.info.fretted === true && viewRow.view === ScoreDocument.Tablature
                            enabled: visible
                            implicitWidth: Theme.toolSmall
                            implicitHeight: Theme.toolSmall
                            padding: (Theme.toolSmall - Theme.icon) / 2
                            iconPath: Icons.tabRhythm
                            tip: qsTr("Tablature rhythm: first voice with notes.")
                            checked: {
                                void root.document.tabRhythm;
                                void root.document.mixedTabRhythms;
                                return root.document.trackTabRhythm(trackPanel.index) !== ScoreDocument.TabRhythmHide;
                            }
                            Accessible.role: Accessible.CheckBox
                            Accessible.name: qsTr("Tablature rhythm")
                            Accessible.description: tip
                            Accessible.checkable: true
                            Accessible.checked: checked
                            onClicked: {
                                // Auto leaves the rhythm to notation when both views are shown.
                                root.document.setTrackTabRhythm(trackPanel.index,
                                                               checked ? ScoreDocument.TabRhythmHide
                                                                       : ScoreDocument.TabRhythmAuto);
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
                    TextButton {
                        Layout.preferredHeight: Theme.tool
                        id: soundButton

                        objectName: "trackSoundButton"
                        Layout.fillWidth: true
                        visible: trackPanel.info.program >= 0
                        iconPath: Icons.sound
                        text: trackPanel.info.sound ?? ""
                        Accessible.name: qsTr("Sound: %1").arg(text)
                        onClicked: {
                            programMenu.track = trackPanel.index;
                            programMenu.popup(soundButton, 0, soundButton.height + 4);
                        }
                    }

                    // Strings and a capo bar: the tuning under its button.
                    Section {
                        text: qsTr("Tuning")
                        visible: trackPanel.info.fretted === true
                    }
                    TextButton {
                        Layout.preferredHeight: Theme.tool
                        objectName: "trackTuningButton"
                        Layout.fillWidth: true
                        visible: trackPanel.info.fretted === true
                        iconPath: Icons.tuning
                        text: qsTr("Tuning and capo")
                        Accessible.name: qsTr("Tuning and capo")
                        onClicked: root.tuningTrack = trackPanel.tuningOpen ? -1 : trackPanel.index
                    }
                    // Made only while the tuning shows.
                    Loader {
                        id: tuning

                        Layout.fillWidth: true
                        Layout.preferredHeight: item ? item.implicitHeight : 0
                        active: trackPanel.tuningOpen
                        onLoaded: Qt.callLater(() => trackFlick.reveal(tuning))

                        sourceComponent: TuningFields {
                            objectName: "tuningFields"
                            document: root.document
                            track: trackPanel.index
                            info: trackPanel.info
                        }
                    }

                    // Its effects, in the lower panel.
                    Section {
                        text: qsTr("Effects")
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
                    TextButton {
                        Layout.preferredHeight: Theme.tool
                        objectName: "trackEffectsButton"
                        Layout.fillWidth: true
                        text: qsTr("Open its effects")
                        Accessible.name: qsTr("Open the effects of this track")
                        onClicked: root.effectsRequested(trackPanel.index)
                    }

                    // Removing the current track when the song has more than one.
                    Section {
                        visible: root.trackCount > 1
                        text: qsTr("Tracks")
                    }
                    TextButton {
                        Layout.preferredHeight: Theme.tool
                        objectName: "trackRemoveButton"
                        Layout.fillWidth: true
                        visible: root.trackCount > 1
                        kind: "danger"
                        iconPath: Icons.trash
                        text: qsTr("Remove track")
                        onClicked: root.document.removeTrack(trackPanel.index)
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
