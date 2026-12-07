// SPDX-License-Identifier: AGPL-3.0-or-later
// The song panel, docked at the right of the score: what the whole song is
// (title, artist, credits, tempo, signatures, length) and its tracks, each in
// its own hue with its mix, how its volume and pan change during the song,
// and its tuning. Every change is one edit of the document, so Ctrl+Z takes
// it back.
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

    /// Its width while it shows.
    readonly property real fullWidth: 320
    /// The width of the names before the fields.
    readonly property real labelWidth: 92

    /// The track whose tuning shows under its row, -1 for none.
    property int tuningTrack: -1

    /// Shows the tuning of `track` under its row.
    function openTuning(track: int) {
        tuningTrack = track;
    }

    /// Scrolls the panel so that all of `item` shows.
    function reveal(item: Item) {
        const top = item.mapToItem(flick.contentItem, 0, 0).y;
        const bottom = top + item.height + 12;
        if (bottom > flick.contentY + flick.height) {
            flick.contentY = Math.min(top - 12, bottom - flick.height);
        } else if (top < flick.contentY) {
            flick.contentY = Math.max(0, top - 12);
        }
    }

    color: Theme.bar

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
            Layout.fillWidth: true
            text: credit.credits[credit.line] ?? ""
            Accessible.name: credit.name
            onEditingFinished: root.document.setCredit(credit.line, text)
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
                    ToolTip.delay: 300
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

        implicitWidth: 24
        implicitHeight: 24
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.CheckBox
        Accessible.name: tip
        Accessible.checked: checked
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: tip

        background: Rectangle {
            radius: Theme.radiusSmall - 1
            color: toggle.checked ? toggle.tint : toggle.hovered ? Theme.pressed : Theme.hover
            border.width: toggle.visualFocus ? 2 : 0
            border.color: Theme.accentInk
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
                text: qsTr("Song and tracks")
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
                keys: KeyMap.labels["view.songAndTracks"] ?? ""
                onClicked: root.closeRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        Flickable {
            id: flick

            Layout.fillWidth: true
            Layout.fillHeight: true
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
                width: root.fullWidth - 29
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
                        Layout.fillWidth: true
                        text: root.document.songTitle
                        Accessible.name: qsTr("Title")
                        onEditingFinished: root.document.setSongTitle(text)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: songGroup.open

                    FieldLabel {
                        text: qsTr("Artist")
                    }
                    Field {
                        Layout.fillWidth: true
                        text: root.document.artist
                        Accessible.name: qsTr("Artist")
                        onEditingFinished: root.document.setArtist(text)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: songGroup.open

                    FieldLabel {
                        text: qsTr("Tempo")
                    }

                    Stepper {
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Tempo")
                        from: 10
                        to: 999
                        value: root.document.tempo
                        textFromValue: (value, locale) => qsTr("♩ = %1").arg(value)
                        valueFromText: (text, locale) => parseInt(text.replace(/[^0-9]/g, ""))
                        onValueModified: root.document.setTempo(value)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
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
                    onEditingFinished: root.document.setCredit(8, text)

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

                // The tracks' heading, with nothing to fold.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Layout.preferredHeight: 1
                    color: Theme.line
                }
                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 2
                    Layout.preferredHeight: 24
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Tracks")
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.inkSoft
                    Accessible.role: Accessible.Heading
                }

                Repeater {
                    id: trackRows

                    // A model rather than the list itself: a mute or an added
                    // track changes its rows instead of making every row again.
                    model: root.document.trackList

                    delegate: Rectangle {
                        id: row

                        objectName: "trackRow"

                        required property int index
                        required property var modelData
                        readonly property bool shown: root.document.track === index
                        readonly property bool tuningOpen: root.tuningTrack === index
                                                           && modelData.fretted === true
                        /// The track's hue, the same wherever it shows.
                        readonly property color hue: Theme.trackHue(index)
                        /// While its name is being typed.
                        property bool renaming: false
                        /// How its volume and pan change during the song, and
                        /// which of them do (ADR-0193).
                        readonly property var lanes: modelData.mixLane ?? ({})
                        readonly property var changing: ["volume", "pan"].filter(p => lanes[p] !== undefined)
                        /// Its height with the tuning closed.
                        readonly property real closedHeight: 76 + (changing.length > 0
                                                                   ? 2 + 22 * changing.length : 0)

                        // A double click on the name types another: Enter keeps
                        // it, Escape leaves the name as it was.
                        function rename() {
                            nameField.text = modelData.name;
                            renaming = true;
                            nameField.forceActiveFocus();
                            nameField.selectAll();
                        }

                        Layout.fillWidth: true
                        Layout.preferredHeight: closedHeight + (tuningOpen ? tuning.implicitHeight + 14 : 0)
                        radius: Theme.radiusCard
                        clip: tuning.active
                        // Tab reaches the track: Space or Enter shows it, F2
                        // types another name (ADR-0235).
                        activeFocusOnTab: true
                        Keys.onSpacePressed: root.document.track = row.index
                        Keys.onReturnPressed: root.document.track = row.index
                        Keys.onEnterPressed: root.document.track = row.index
                        Keys.onPressed: event => {
                            if (event.key === Qt.Key_F2 && !renaming) {
                                rename();
                                event.accepted = true;
                            }
                        }
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: modelData.name
                        Accessible.description: modelData.detail
                        Accessible.checked: shown
                        // A card of its own; the track shown wears its hue,
                        // and the one Tab reached the ring of the keyboard.
                        border.width: activeFocus ? 2 : 1
                        border.color: activeFocus ? Theme.accentInk : shown ? Qt.alpha(hue, 0.6) : Theme.line
                        color: shown ? Qt.alpha(hue, Theme.dark ? 0.14 : 0.09)
                                     : hover.hovered ? Theme.hover : "transparent"
                        // The tuning stays in sight as it opens.
                        onHeightChanged: {
                            if (tuningOpen) {
                                root.reveal(row);
                            }
                        }

                        Behavior on Layout.preferredHeight {
                            NumberAnimation {
                                duration: Theme.calm
                                easing.type: Easing.OutCubic
                            }
                        }

                        HoverHandler {
                            id: hover
                        }

                        TapHandler {
                            onTapped: root.document.track = row.index
                        }

                        RowLayout {
                            id: header

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            height: 44
                            anchors.leftMargin: 8
                            anchors.rightMargin: 4
                            spacing: 9
                            // A track that mute or solo keeps quiet fades.
                            opacity: row.modelData.audible ? 1.0 : 0.45

                            Rectangle {
                                Layout.preferredWidth: 28
                                Layout.preferredHeight: 28
                                radius: Theme.radiusSmall
                                color: Qt.alpha(row.hue, Theme.dark ? 0.24 : 0.16)

                                Icon {
                                    anchors.centerIn: parent
                                    width: 18
                                    height: 18
                                    solid: true
                                    path: Icons.instrument(row.modelData.icon ?? "")
                                    color: row.hue
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0

                                PlainLabel {
                                    Layout.fillWidth: true
                                    visible: !row.renaming
                                    text: row.modelData.name
                                    font.pixelSize: Theme.fontBody
                                    font.weight: Font.DemiBold
                                    color: Theme.ink
                                    elide: Text.ElideRight
                                    // A double click types another name, as F2
                                    // does on the row, which says the name.
                                    Accessible.ignored: true

                                    TapHandler {
                                        onDoubleTapped: row.rename()
                                    }
                                }
                                Field {
                                    id: nameField

                                    objectName: "trackNameField"
                                    Layout.fillWidth: true
                                    visible: row.renaming
                                    Accessible.name: qsTr("Track name")
                                    onEditingFinished: {
                                        if (row.renaming) {
                                            row.renaming = false;
                                            root.document.setTrackName(row.index, text);
                                        }
                                    }
                                    Keys.onEscapePressed: row.renaming = false
                                }
                                PlainLabel {
                                    Layout.fillWidth: true
                                    visible: !row.renaming
                                    text: row.modelData.detail
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.inkSoft
                                    elide: Text.ElideRight
                                }
                            }

                            // The General MIDI program it plays (ADR-0206); a
                            // drum track plays the kit.
                            IconButton {
                                id: soundButton

                                objectName: "trackSoundButton"
                                implicitWidth: Theme.toolSmall
                                implicitHeight: Theme.toolSmall
                                padding: 5
                                visible: row.modelData.program >= 0
                                opacity: hover.hovered || hovered || visualFocus || row.shown
                                         || (programMenu.opened && programMenu.track === row.index)
                                         ? 1.0 : 0.55
                                iconPath: Icons.sound
                                tip: qsTr("Sound: %1").arg(row.modelData.sound)
                                onClicked: {
                                    programMenu.track = row.index;
                                    programMenu.popup(soundButton, 0, soundButton.height + 4);
                                }
                            }

                            // Strings and a capo bar: the tuning under the row.
                            IconButton {
                                implicitWidth: Theme.toolSmall
                                implicitHeight: Theme.toolSmall
                                padding: 5
                                visible: row.modelData.fretted === true
                                opacity: hover.hovered || hovered || visualFocus || row.shown
                                         || row.tuningOpen ? 1.0 : 0.55
                                checked: row.tuningOpen
                                iconPath: Icons.tuning
                                tip: qsTr("Tuning and capo")
                                onClicked: root.tuningTrack = row.tuningOpen ? -1 : row.index
                            }

                            IconButton {
                                Layout.leftMargin: 4
                                implicitWidth: Theme.toolSmall
                                implicitHeight: Theme.toolSmall
                                padding: 5
                                visible: trackRows.count > 1
                                opacity: hover.hovered || hovered || visualFocus || row.shown
                                         ? 1.0 : 0.45
                                danger: true
                                iconPath: Icons.trash
                                tip: qsTr("Remove track")
                                onClicked: root.document.removeTrack(row.index)
                            }
                        }

                        // The track's mix (ADR-0039): mute, solo, volume and
                        // pan. Playback hears a fader while it moves; letting go
                        // keeps it as one undo step.
                        RowLayout {
                            id: mixRow

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: header.bottom
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            height: 24
                            spacing: 5

                            MixToggle {
                                text: qsTr("M", "mute")
                                tip: qsTr("Mute")
                                checked: row.modelData.mute
                                tint: Theme.danger
                                onClicked: root.document.setTrackMix(row.index, volume.value, pan.value,
                                                                     !row.modelData.mute, row.modelData.solo)
                            }
                            MixToggle {
                                text: qsTr("S", "solo")
                                tip: qsTr("Solo")
                                checked: row.modelData.solo
                                tint: Theme.solo
                                onClicked: root.document.setTrackMix(row.index, volume.value, pan.value,
                                                                     row.modelData.mute, !row.modelData.solo)
                            }
                            Fader {
                                id: volume

                                Layout.fillWidth: true
                                Layout.leftMargin: 4
                                tint: row.hue
                                from: 0
                                to: 1
                                value: row.modelData.volume
                                // With changes during the song, it is the start.
                                tip: row.changing.length > 0
                                     ? qsTr("Volume at the start %1 %").arg(Math.round(value * 100))
                                     : qsTr("Volume %1 %").arg(Math.round(value * 100))
                                onMoved: root.document.previewTrackMix(row.index, value, pan.value)
                                onReleased: root.document.setTrackMix(row.index, value, pan.value,
                                                                      row.modelData.mute, row.modelData.solo)
                            }
                            Fader {
                                id: pan

                                Layout.preferredWidth: 68
                                tint: row.hue
                                centred: true
                                from: -1
                                to: 1
                                value: row.modelData.pan
                                tip: (row.changing.length > 0 ? qsTr("At the start: %1") : "%1").arg(
                                         value < -0.005 ? qsTr("Pan %1 % left").arg(Math.round(-value * 100))
                                                        : value > 0.005 ? qsTr("Pan %1 % right").arg(Math.round(value * 100))
                                                                        : qsTr("Pan centre"))
                                onMoved: root.document.previewTrackMix(row.index, volume.value, value)
                                onReleased: root.document.setTrackMix(row.index, volume.value, value,
                                                                      row.modelData.mute, row.modelData.solo)
                            }
                        }

                        // How the volume and pan change during the song: only
                        // on a track whose do (ADR-0193).
                        Column {
                            id: mixLanes

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: mixRow.bottom
                            anchors.topMargin: row.changing.length > 0 ? 6 : 0
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 4

                            Repeater {
                                model: row.changing

                                delegate: MixLane {
                                    required property string modelData

                                    width: mixLanes.width
                                    drawn: row.lanes[modelData]
                                    parameter: modelData
                                    hue: row.hue
                                    track: row.index
                                }
                            }
                        }

                        // Made only while the tuning shows or closes: a song with many
                        // tracks would otherwise build every row's fields again
                        // whenever a track is added or removed.
                        Loader {
                            id: tuning

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: mixLanes.bottom
                            anchors.topMargin: 10
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            active: row.tuningOpen || row.height > row.closedHeight + 1
                            opacity: row.tuningOpen ? 1.0 : 0.0

                            sourceComponent: TuningFields {
                                objectName: "tuningFields"
                                document: root.document
                                track: row.index
                                info: row.modelData
                            }

                            Behavior on opacity {
                                NumberAnimation {
                                    duration: Theme.calm
                                }
                            }
                        }
                    }
                }

                // One menu of sounds for every row: the button sets its track.
                ProgramMenu {
                    id: programMenu

                    objectName: "programMenu"
                    document: root.document
                }

                TextButton {
                    id: addButton

                    Layout.fillWidth: true
                    Layout.topMargin: 2
                    iconPath: Icons.plus
                    text: qsTr("Add track…")
                    onClicked: addMenu.popup(addButton, 0, addButton.height + 4)

                    AppMenu {
                        id: addMenu

                        readonly property var presets: root.document.instrumentPresets

                        AppMenu {
                            id: guitarMenu

                            title: qsTr("Guitars")

                            Instantiator {
                                model: addMenu.presets.filter(p => p.group === "guitar")
                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    iconPath: Icons.instrument(modelData.icon ?? "")
                                    iconSolid: true
                                    onTriggered: root.document.addTrack(modelData.id)
                                }
                                onObjectAdded: (index, object) => guitarMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => guitarMenu.removeItem(object)
                            }
                        }

                        AppMenu {
                            id: bassMenu

                            title: qsTr("Basses")

                            Instantiator {
                                model: addMenu.presets.filter(p => p.group === "bass")
                                delegate: AppMenuItem {
                                    required property var modelData

                                    text: modelData.name
                                    iconPath: Icons.instrument(modelData.icon ?? "")
                                    iconSolid: true
                                    onTriggered: root.document.addTrack(modelData.id)
                                }
                                onObjectAdded: (index, object) => bassMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => bassMenu.removeItem(object)
                            }
                        }

                        AppMenuSeparator {}

                        Instantiator {
                            model: addMenu.presets.filter(p => p.group === "other")
                            delegate: AppMenuItem {
                                required property var modelData

                                text: modelData.name
                                iconPath: Icons.instrument(modelData.icon ?? "")
                                iconSolid: true
                                onTriggered: root.document.addTrack(modelData.id)
                            }
                            // After the two submenus and the separator.
                            onObjectAdded: (index, object) => addMenu.insertItem(index + 3, object)
                            onObjectRemoved: (index, object) => addMenu.removeItem(object)
                        }
                    }
                }

                Item {
                    Layout.preferredHeight: 8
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
