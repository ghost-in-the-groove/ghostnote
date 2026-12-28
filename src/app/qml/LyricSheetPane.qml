// SPDX-License-Identifier: AGPL-3.0-or-later
// The lyric sheet (ADR-0480): the lyrics of the caret's staff as lines of text
// under their notes, in the place of the score. A line is written as in any
// text field, its syllables settling on the notes; one that falls wrong is
// dragged to its note, or all of them are marked by ear while the song plays.
pragma ComponentBehavior: Bound

import QtCore as Core
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

FocusScope {
    id: root

    required property ScoreDocument document
    required property AudioController playback
    /// Whether what is shown over the words is kept for the next time.
    property bool remember: false
    /// What is shown over the words (LyricRowItem.Music).
    property int music: LyricRowItem.Melody
    readonly property alias sheet: lines
    /// The text of the line being written.
    readonly property alias field: field
    /// How far the lines are from the sides.
    readonly property real margin: Math.max(24, (width - 1180) / 2)
    /// The metronome counted in before marking asked for it.
    property bool countedIn: false
    /// When the last tap came during the count-in, in milliseconds.
    property real earlyTap: 0
    /// Where the marking under way started, in seconds; -1 with none.
    property real markedFrom: -1

    signal closed()
    /// Playback starts from here while it is stopped.
    signal placeRequested(real seconds)

    /// Shows the line at the caret and writes in it.
    function open() {
        lines.active = true;
        showCaretRow();
        field.forceActiveFocus();
    }
    /// Leaves the sheet, with what was marked by ear so far.
    function close() {
        stopMarking();
        lines.active = false;
        closed();
    }
    function showCaretRow() {
        const row = lines.rowAtCaret();
        list.positionViewAtIndex(Math.max(0, row), ListView.Center);
        lines.row = row;
        field.text = lines.text;
        field.cursorPosition = field.length;
    }
    /// Writes line `row` from `position` on.
    function write(row: int, position: int) {
        lines.row = row;
        field.text = lines.text;
        field.cursorPosition = Math.max(0, Math.min(position, field.length));
        field.forceActiveFocus();
    }
    function itemOf(row: int): LyricRowItem {
        const line = list.itemAtIndex(row);
        return line ? line.item : null;
    }
    // The line above or below, the cursor staying under or over where it was.
    function writeBeside(by: int) {
        const from = itemOf(lines.row);
        const row = lines.row + by;
        if (row < 0 || row >= lines.count)
            return;
        const x = from ? from.cursorRectangle.x : 0;
        list.positionViewAtIndex(row, ListView.Contain);
        const to = itemOf(row);
        write(row, to ? to.positionAt(x, by < 0 ? to.lastLine() : 0) : 0);
    }
    function takeWord(position: int) {
        field.cursorPosition = position;
        field.selectWord();
    }
    function startMarking() {
        if (playback.playingSong)
            playback.stopPlayback();
        const from = lines.startMarking();
        if (from < 0)
            return;
        markedFrom = from;
        earlyTap = 0;
        countedIn = playback.countIn;
        playback.countIn = true;
        playback.seek(from);
        playback.togglePlayback();
        tapper.forceActiveFocus();
    }
    function tap() {
        if (playback.countingIn)
            earlyTap = Date.now();
        else if (playback.playingSong)
            lines.mark(playback.position);
    }
    function stopMarking() {
        if (!lines.marking)
            return;
        lines.finishMarking();
        write(Math.max(0, lines.row), 1e6);
    }

    LyricSheetModel {
        id: lines

        objectName: "lyricSheetModel"
        document: root.document
        position: root.visible && root.playback.playingSong && !root.playback.countingIn
                  ? root.playback.position : -1
        onFieldReset: cursor => {
            field.text = lines.text;
            field.cursorPosition = Math.max(0, Math.min(cursor, field.length));
        }
        // The caret of the score goes along, and playback starts from it.
        onRowChanged: {
            if (lines.row < 0 || !root.visible || root.playback.playingSong)
                return;
            lines.caretToRow(lines.row);
            const from = lines.secondsAt(lines.row);
            if (from >= 0)
                root.placeRequested(from);
        }
        // Ended here or by an edit of the song, as an undo.
        onMarkingChanged: {
            if (lines.marking || root.markedFrom < 0)
                return;
            root.markedFrom = -1;
            root.playback.countIn = root.countedIn;
            if (root.playback.playingSong)
                root.playback.stopPlayback();
            // What is tapped goes with it.
            if (root.activeFocus)
                field.forceActiveFocus();
        }
        onPlayedChanged: {
            if (lines.playedRow >= 0)
                list.positionViewAtIndex(lines.playedRow, ListView.Contain);
        }
        // Another song, or another track at the caret.
        onModelReset: {
            if (lines.active)
                Qt.callLater(root.showCaretRow);
        }
    }
    Loader {
        id: prefs

        active: root.remember
        sourceComponent: Core.Settings {
            category: "Lyrics"
            property int music: LyricRowItem.Melody
        }
        onLoaded: root.music = Math.max(LyricRowItem.Melody, Math.min(item.music, LyricRowItem.Chords))
    }
    Connections {
        target: root.playback

        function onPlayingSongChanged() {
            if (!root.playback.playingSong)
                root.stopMarking();
        }
        // A tap just before the first note is one on it.
        function onCountingInChanged() {
            if (!root.playback.countingIn && lines.marking && Date.now() - root.earlyTap < 250)
                lines.mark(root.markedFrom + 0.03);
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.desk
    }
    // Clicks between the lines do not reach the score: the keyboard goes back
    // to the field, which Tab reaches.
    MouseArea {
        Accessible.ignored: true
        anchors.fill: parent
        onPressed: field.forceActiveFocus()
        onWheel: wheel => wheel.accepted = true
    }

    Rectangle {
        id: bar

        /// Too narrow for how words are split, which is then on the foot.
        readonly property bool narrow: width <= 860

        anchors.top: parent.top
        width: parent.width
        height: Theme.tool + 16
        color: Theme.bar
        z: 2

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.line
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            spacing: 10

            PlainLabel {
                text: qsTr("Lyrics")
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            PlainLabel {
                Layout.fillWidth: true
                text: root.document.trackNames[root.document.caretTrack] ?? ""
                font.pixelSize: Theme.fontBody
                color: Theme.inkSoft
                elide: Text.ElideRight
            }
            SegmentedControl {
                objectName: "lyricMusic"
                labels: [qsTr("Melody"), qsTr("Tablature"), qsTr("Chords")]
                hints: [qsTr("Notes over the words"), qsTr("Tablature over the words"),
                        qsTr("Only chords over the words")]
                enabledChoices: [true, lines.fretted, true]
                currentIndex: root.music === LyricRowItem.Tablature && !lines.fretted
                              ? LyricRowItem.Melody : root.music
                onActivated: index => {
                    root.music = index;
                    if (prefs.item)
                        prefs.item.music = index;
                    field.forceActiveFocus();
                }
            }
            Loader {
                active: !bar.narrow
                visible: active
                sourceComponent: syllables
            }
            TextButton {
                objectName: "lyricMark"
                text: qsTr("Mark by ear")
                enabled: !lines.empty && !lines.marking
                onClicked: root.startMarking()
            }
            TextButton {
                objectName: "lyricClear"
                text: qsTr("Clear")
                enabled: !lines.empty && !lines.marking
                onClicked: {
                    lines.clear();
                    root.write(0, 0);
                }
            }
            TextButton {
                objectName: "lyricClose"
                kind: "main"
                text: qsTr("Done")
                onClicked: root.close()
            }
        }
    }

    Component {
        id: syllables

        SegmentedControl {
            objectName: "lyricSyllables"
            labels: [qsTr("Spanish"), qsTr("Hyphens")]
            hints: [qsTr("Split words by the rules of Spanish"),
                    qsTr("Split words only where you write a hyphen")]
            currentIndex: lines.spanish ? 0 : 1
            onActivated: index => {
                lines.spanish = index === 0;
                field.forceActiveFocus();
            }
        }
    }

    ListView {
        id: list

        objectName: "lyricRows"
        anchors.top: bar.bottom
        anchors.bottom: foot.top
        width: parent.width
        clip: true
        model: lines
        currentIndex: lines.row
        highlightMoveDuration: Theme.calm
        highlightResizeDuration: 0
        cacheBuffer: 400
        boundsBehavior: Flickable.StopAtBounds
        activeFocusOnTab: false
        topMargin: 8
        bottomMargin: 40
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Lines of the lyrics")
        ScrollBar.vertical: Scroll {}

        delegate: Item {
            id: line

            required property int index
            required property string heading
            required property string pass
            required property int measure
            required property int leftover
            required property bool runsOn
            required property string text
            readonly property bool written: line.index === lines.row && !lines.marking
            readonly property alias item: words

            width: list.width
            height: title.height + band.height
            Accessible.role: Accessible.ListItem
            Accessible.name: line.text.length > 0 ? line.text
                                                  : qsTr("Empty line at measure %1").arg(line.measure)

            Item {
                id: title

                width: parent.width
                height: line.heading.length > 0 ? titleRow.height + 30 : 0
                visible: height > 0

                Row {
                    id: titleRow

                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    x: root.margin
                    spacing: 8

                    PlainLabel {
                        id: headingLabel

                        text: line.heading
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    PlainLabel {
                        anchors.baseline: headingLabel.baseline
                        text: line.pass
                        font.pixelSize: Theme.fontBody
                        color: Theme.inkSoft
                    }
                }
            }
            Rectangle {
                id: band

                anchors.top: title.bottom
                width: parent.width
                height: words.implicitHeight + 16 + (notice.visible ? notice.height + 4 : 0)
                color: line.written ? Theme.surface : "transparent"

                // From the keyboard, Up and Down change lines in the field.
                MouseArea {
                    Accessible.ignored: true
                    anchors.fill: parent
                    cursorShape: Qt.IBeamCursor
                    enabled: !lines.marking
                    onClicked: mouse => root.write(line.index, mouse.x < words.x ? 0 : 1e6)
                }
                PlainLabel {
                    x: root.margin
                    y: 8
                    text: line.measure
                    font: Theme.figuresSmall
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                LyricRowItem {
                    id: words

                    x: root.margin + 40
                    y: 8
                    width: parent.width - x - root.margin
                    height: implicitHeight
                    sheet: lines
                    row: line.index
                    music: root.music === LyricRowItem.Tablature && !lines.fretted
                           ? LyricRowItem.Melody : root.music
                    font.pixelSize: Theme.scaled(26)
                    ink: Theme.ink
                    inkSoft: Theme.inkSoft
                    staffLine: Theme.line
                    surface: line.written ? Theme.surface : Theme.desk
                    accent: Theme.accentInk
                    accentText: Theme.surface
                    selection: Theme.accentWash
                    warning: Theme.dangerInk
                    enabled: !lines.marking
                    cursor: line.written ? field.cursorPosition : -1
                    selectionStart: line.written ? field.selectionStart : 0
                    selectionEnd: line.written ? field.selectionEnd : 0
                    onPressed: (position, word) => {
                        root.write(line.index, position);
                        if (word)
                            root.takeWord(position);
                    }
                    onNotePressed: note => {
                        root.write(line.index, 1e6);
                        if (!root.playback.playingSong)
                            root.playback.auditionMidi(lines.pitchAt(line.index, note));
                    }
                    onDropped: (syllable, note) => {
                        root.write(line.index, 1e6);
                        lines.moveSyllable(line.index, syllable, note);
                    }

                    Rectangle {
                        objectName: "lyricCursor"
                        visible: line.written && field.activeFocus && blink.shown
                                 && field.selectionStart === field.selectionEnd && !words.dragging
                        x: words.cursorRectangle.x - 1
                        y: words.cursorRectangle.y
                        width: 2
                        height: words.cursorRectangle.height
                        color: Theme.accentInk
                    }
                }
                Row {
                    id: notice

                    visible: line.leftover > 0 && !lines.marking
                    x: words.x
                    anchors.top: words.bottom
                    spacing: 10

                    PlainLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("%n syllable(s) without a note", "", line.leftover)
                        font.pixelSize: Theme.fontBody
                        color: Theme.dangerInk
                    }
                    TextButton {
                        text: qsTr("Split the longest note")
                        onClicked: {
                            root.write(line.index, 1e6);
                            lines.splitNote(line.index);
                        }
                    }
                    TextButton {
                        visible: line.runsOn
                        text: qsTr("Go on in the next line")
                        onClicked: {
                            root.write(line.index, 1e6);
                            lines.runOn(line.index);
                        }
                    }
                }
            }
        }

        footer: Item {
            width: list.width
            height: visible ? extra.height + 40 : 0
            // With no line to place them on, the words in the middle say so.
            visible: lines.count > 0 && lines.unplaced.length > 0

            Column {
                id: extra

                x: root.margin + 40
                y: 24
                width: parent.width - x - root.margin
                spacing: 4

                PlainLabel {
                    text: qsTr("Lines without music")
                    font.pixelSize: Theme.fontTitle
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
                PlainLabel {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("The song has no notes left for these. They are not saved with it.")
                    font.pixelSize: Theme.fontBody
                    color: Theme.inkSoft
                }
                PlainLabel {
                    objectName: "lyricUnplaced"
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: lines.unplaced.join("\n")
                    font.pixelSize: Theme.scaled(18)
                    color: Theme.ink
                }
                TextButton {
                    text: qsTr("Remove")
                    onClicked: lines.dropUnplaced()
                }
            }
        }
    }

    // What there is to sing on: nothing on drums or in an empty track.
    PlainLabel {
        objectName: "lyricNothing"
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        visible: lines.count === 0
        text: qsTr("This track has no notes to sing. Write its melody first, or choose another track.")
        font.pixelSize: Theme.fontTitle
        color: Theme.inkSoft
    }

    // The keyboard writes here, out of sight: the line shows the text and the
    // cursor. It stands under the cursor for the windows of input methods.
    TextInput {
        id: field

        objectName: "lyricField"
        readonly property Item line: list.currentItem
        readonly property rect at: line ? line.item.cursorRectangle : Qt.rect(0, 0, 0, 0)

        x: line ? root.margin + 40 + at.x : 0
        y: line ? list.y - list.contentY + line.y + line.height - line.item.height + at.y : 0
        width: 200
        height: Math.max(1, at.height)
        opacity: 0
        focus: true
        activeFocusOnTab: true
        enabled: !lines.marking && lines.count > 0
        clip: true
        Accessible.role: Accessible.EditableText
        Accessible.name: qsTr("Lyrics of the line")
        Accessible.description: lines.hint
        onTextEdited: lines.type(text)
        onCursorPositionChanged: blink.wake()
        onActiveFocusChanged: blink.wake()

        // The keys of the window that the field would not take (undo) or that
        // mean something else in it.
        Keys.onPressed: event => {
            const plain = !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier
                                               | Qt.MetaModifier));
            const shift = event.modifiers & Qt.ShiftModifier;
            event.accepted = true;
            if (event.matches(StandardKey.Undo))
                root.document.undo();
            else if (event.matches(StandardKey.Redo))
                root.document.redo();
            else if (event.matches(StandardKey.Paste) && lines.pasteLines())
                return;
            else if (event.modifiers & Qt.AltModifier
                     && (event.key === Qt.Key_Left || event.key === Qt.Key_Right))
                lines.nudge(cursorPosition, event.key === Qt.Key_Left ? -1 : 1);
            else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                lines.breakLine(selectionEnd, event.modifiers !== Qt.NoModifier
                                              && event.modifiers !== Qt.KeypadModifier);
            else if (plain && event.key === Qt.Key_Backspace && cursorPosition === 0
                     && selectionStart === selectionEnd)
                lines.joinUp();
            else if (plain && event.key === Qt.Key_Up)
                root.writeBeside(-1);
            else if (plain && event.key === Qt.Key_Down)
                root.writeBeside(1);
            else if (plain && !shift && event.key === Qt.Key_Left && cursorPosition === 0
                     && lines.row > 0)
                root.write(lines.row - 1, 1e6);
            else if (plain && !shift && event.key === Qt.Key_Right && cursorPosition === length
                     && lines.row + 1 < lines.count)
                root.write(lines.row + 1, 0);
            else if (event.key === Qt.Key_Escape)
                root.close();
            else
                event.accepted = false;
        }
    }
    Timer {
        id: blink

        property bool shown: true

        function wake() {
            shown = true;
            if (running)
                restart();
        }

        interval: 530
        repeat: true
        running: field.activeFocus && root.visible
        onTriggered: shown = !shown
    }

    Rectangle {
        id: foot

        anchors.bottom: parent.bottom
        width: parent.width
        height: lines.marking ? tapper.height : Theme.control + 10
        color: Theme.bar
        z: 2

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.line
        }
        RowLayout {
            visible: !lines.marking
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            spacing: 10

            PlainLabel {
                objectName: "lyricHint"
                Layout.fillWidth: true
                text: lines.hint
                font.pixelSize: Theme.fontBody
                color: Theme.inkSoft
                elide: Text.ElideRight
                Accessible.role: Accessible.StatusBar
                Accessible.name: text
            }
            Loader {
                active: bar.narrow
                visible: active
                sourceComponent: syllables
            }
            TextButton {
                objectName: "lyricSettle"
                visible: !lines.settled
                text: qsTr("Place them again")
                onClicked: {
                    lines.settle();
                    field.forceActiveFocus();
                }
            }
        }

        // Marking by ear: a key or a click on each syllable as it is sung.
        AbstractButton {
            id: tapper

            objectName: "lyricTap"
            visible: lines.marking
            anchors.bottom: parent.bottom
            width: parent.width
            height: Theme.scaled(112)
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Mark %1").arg(lines.nextSyllable)
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            onPressed: root.tap()
            Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_Space
                                                               || event.key === Qt.Key_Escape
                                                               || event.key === Qt.Key_Return
            Keys.onPressed: event => {
                event.accepted = true;
                if (event.key === Qt.Key_Escape)
                    root.stopMarking();
                else if (event.key !== Qt.Key_Space && event.key !== Qt.Key_Return
                         && event.key !== Qt.Key_Enter)
                    event.accepted = false;
                else if (!event.isAutoRepeat)
                    root.tap();
            }
            Keys.onReleased: event => event.accepted = event.key === Qt.Key_Space

            background: Rectangle {
                color: tapper.down ? Qt.darker(Theme.accent, 1.18) : Theme.accent
            }
            contentItem: Item {
                PlainLabel {
                    id: tapHint

                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 14
                    text: lines.marked > 0
                          ? qsTr("Space or click on each syllable. Esc ends.")
                          : qsTr("Listen, then press Space or click here on each syllable. Esc ends.")
                    font.pixelSize: Theme.fontBody
                    color: Theme.accentText
                }
                PlainLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: tapHint.bottom
                    anchors.topMargin: 6
                    text: lines.nextSyllable
                    font.pixelSize: Theme.scaled(38)
                    font.weight: Font.DemiBold
                    color: Theme.accentText
                }
            }
        }
    }
}
