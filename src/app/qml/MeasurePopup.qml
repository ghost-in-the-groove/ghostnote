// SPDX-License-Identifier: AGPL-3.0-or-later
// The caret's measure, in the parts a person reaches for most first: its time
// and key signatures, tempo and section; its repeats and endings; its signs and
// jumps; its clef and tuning; its swing and closing barline. The header names
// the measure and stays put, as do the buttons that insert or delete one; the
// parts between them scroll in a room kept clear of the scroll bar. A part that
// is folded says in a line what it sets.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor

    readonly property var marks: document.caretNavigation
    readonly property var repeats: document.caretRepeats
    readonly property var endings: Array.from(repeats.endings ?? [])
    readonly property var tempo: document.caretTempo
    readonly property var tuning: document.caretTuning
    // A tuning change keeps the tablature's frets instead of the sound.
    property bool keepFrets: false
    // The beat as a metronome mark of the music font, dotted when it is.
    readonly property string beatSymbol: {
        const notes = {
            "1": "",
            "2": "",
            "4": "",
            "8": "",
            "16": "",
            "32": ""
        };
        return (notes[tempo.beat] ?? "") + (tempo.dotted === true ? "" : "");
    }
    /// One width for the name of every field, in every part.
    readonly property real labelWidth: 132
    /// The room kept at the right of the parts for the scroll bar.
    readonly property real gutter: 12
    /// The room the view leaves it, top to bottom.
    readonly property real room: (parent ? parent.height : 640) - 16 - topPadding - bottomPadding
    /// Several measures are selected: what is edited here is the caret's only.
    readonly property bool selecting: document.hasSelection
                                      && document.selectionLast > document.selectionFirst

    // The signs that start a measure and the directions that end it, one
    // choice in each: key in the measure's navigation, name.
    readonly property var signs: [
        {
            key: "segno",
            label: qsTr("Segno")
        },
        {
            key: "segnoSegno",
            label: qsTr("Segno segno")
        },
        {
            key: "coda",
            label: qsTr("Coda")
        },
        {
            key: "doubleCoda",
            label: qsTr("Double coda")
        }
    ]
    readonly property var directions: [
        {
            key: "fine",
            label: qsTr("Fine")
        },
        {
            key: "toCoda",
            label: qsTr("To coda")
        },
        {
            key: "toDoubleCoda",
            label: qsTr("To double coda")
        }
    ]
    readonly property var jumpNames: [qsTr("No jump"), qsTr("D.C."), qsTr("D.S."), qsTr("D.S.S.")]
    readonly property var jumpThenNames: [qsTr("to the end"), qsTr("al Fine"), qsTr("al Coda"),
        qsTr("al Double Coda")]
    readonly property var clefNames: [qsTr("Treble"), qsTr("Bass"), qsTr("Alto"), qsTr("Tenor")]
    readonly property var swingNames: [qsTr("Straight"), qsTr("Triplet eighths"),
        qsTr("Triplet sixteenths"), qsTr("Dotted eighths"), qsTr("Dotted sixteenths"),
        qsTr("Scottish eighths"), qsTr("Scottish sixteenths")]
    readonly property var repeatNames: [qsTr("None"), qsTr("The measure before"),
        qsTr("The two measures before")]

    // What each part sets, in a line, for when it is folded.
    readonly property string timeSummary: {
        const parts = [document.caretTimeNumerator + "/" + document.caretTimeDenominator];
        const tonic = (document.caretKeyMinor ? signatures.minorTonics : signatures.majorTonics)[
                          document.caretKeyFifths + 7] ?? "";
        parts.push(document.caretKeyMinor ? qsTr("%1 minor").arg(tonic) : tonic);
        parts.push(qsTr("%1 bpm").arg(tempo.bpm ?? 120));
        if (document.caretSection.length > 0)
            parts.push(document.caretSection);
        return parts.join("  ·  ");
    }
    readonly property string repeatSummary: {
        const parts = [];
        if (repeats.start === true)
            parts.push(qsTr("Start"));
        if ((repeats.times ?? 0) >= 2)
            parts.push(qsTr("End ×%1").arg(repeats.times));
        if (endings.length > 0)
            parts.push(qsTr("Endings %1").arg(endings.join(", ")));
        if (editor.caretRepeat > 0)
            parts.push(repeatNames[editor.caretRepeat]);
        return parts.length > 0 ? parts.join("  ·  ") : qsTr("None");
    }
    readonly property string signSummary: {
        const parts = [];
        for (const sign of signs.concat(directions)) {
            if (marks[sign.key] === true)
                parts.push(sign.label);
        }
        const jump = marks.jump ?? 0;
        if (jump > 0) {
            parts.push((marks.jumpThen ?? 0) > 0 ? jumpNames[jump] + " " + jumpThenNames[marks.jumpThen]
                                                 : jumpNames[jump]);
        }
        return parts.length > 0 ? parts.join("  ·  ") : qsTr("None");
    }
    readonly property string clefSummary: {
        const parts = [];
        if (editor.caretClef >= 0)
            parts.push(qsTr("%1 clef").arg(clefNames[editor.caretClef]));
        if (tuning.fretted === true) {
            const preset = document.tuningPresets.find(choice => choice.id === tuning.preset);
            parts.push(preset ? preset.name : (tuning.notes ?? ""));
        }
        return parts.join("  ·  ");
    }
    readonly property string swingSummary: {
        const parts = [swingNames[document.caretTripletFeel]];
        if (repeats.doubleBar === true)
            parts.push(qsTr("Double barline"));
        return parts.join("  ·  ");
    }

    // The choice of the signs or directions `group` makes in the measure: 0
    // for none, else the place of the first one set, as the list shows it.
    function chosenIn(group: var): int {
        const found = group.findIndex(sign => marks[sign.key] === true);
        return found + 1;
    }
    // Sets the one of `group` at `index` (0 clears them all).
    function chooseIn(group: var, index: int): void {
        const change = {};
        for (const sign of group)
            change[sign.key] = false;
        if (index > 0)
            change[group[index - 1].key] = true;
        document.setNavigation(document.caretMeasure, change);
    }

    // The name before a field, in the one column all of them share.
    component FieldLabel: Label {
        Layout.preferredWidth: root.labelWidth
        Layout.maximumWidth: root.labelWidth
        Layout.alignment: Qt.AlignVCenter
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
    }

    // A part of the popup: its name and, folded, a line of what it sets; open,
    // a grid of names and fields in two columns.
    component Part: ColumnLayout {
        id: part

        property string title
        property string summary
        property bool open: true
        property bool first: false
        default property alias fields: grid.data

        Layout.fillWidth: true
        spacing: 4

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            visible: !part.first
            color: Theme.line
        }

        AbstractButton {
            id: head

            Layout.fillWidth: true
            Layout.topMargin: part.first ? 0 : 2
            implicitHeight: Math.max(Theme.control, headText.implicitHeight + 8)
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.role: Accessible.Button
            Accessible.name: part.title
            Accessible.description: part.open ? "" : part.summary
            onClicked: part.open = !part.open

            background: Rectangle {
                radius: Theme.radiusSmall
                color: head.hovered ? Theme.hover : "transparent"
                border.width: head.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }

            contentItem: RowLayout {
                spacing: 8

                ColumnLayout {
                    id: headText

                    Layout.fillWidth: true
                    Layout.leftMargin: 4
                    spacing: 0

                    Label {
                        Layout.fillWidth: true
                        text: part.title
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !part.open && part.summary.length > 0
                        text: part.summary
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                }
                Icon {
                    Layout.rightMargin: 4
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: 14
                    Layout.preferredHeight: 14
                    path: part.open ? Icons.chevronDown : Icons.chevronRight
                    color: head.hovered ? Theme.ink : Theme.inkSoft
                }
            }
        }

        GridLayout {
            id: grid

            Layout.fillWidth: true
            Layout.bottomMargin: 6
            visible: part.open
            columns: 2
            columnSpacing: 6
            rowSpacing: 8
        }
    }

    // A button with a cross that takes a change away.
    component RemoveButton: IconButton {
        implicitWidth: Theme.toolSmall
        implicitHeight: Theme.toolSmall
        padding: 6
        iconPath: Icons.close
    }

    width: 420
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    contentItem: ColumnLayout {
        id: frame

        spacing: 8

        RowLayout {
            id: header

            Layout.fillWidth: true

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Measure %1").arg(root.document.caretMeasure + 1)
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: root.selecting
                    text: qsTr("Measures %1–%2 are selected; only this one changes here.")
                              .arg(root.document.selectionFirst + 1).arg(root.document.selectionLast + 1)
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }
            }
            IconButton {
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        Flickable {
            id: scroller

            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(96, Math.min(fields.implicitHeight, root.room - header.implicitHeight
                                                          - footer.implicitHeight - 2 * frame.spacing))
            contentWidth: width
            contentHeight: fields.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            clip: contentHeight > height

            ScrollBar.vertical: Scroll {}

            ColumnLayout {
                id: fields

                width: scroller.width - root.gutter
                spacing: 4

                // Time, key, tempo and the section the measure starts.
                Part {
                    first: true
                    title: qsTr("Time, tempo and section")
                    summary: root.timeSummary

                    SignatureFields {
                        id: signatures

                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        labelWidth: root.labelWidth
                        numerator: root.document.caretTimeNumerator
                        denominator: root.document.caretTimeDenominator
                        fifths: root.document.caretKeyFifths
                        minor: root.document.caretKeyMinor
                        onTimeChosen: (numerator, denominator) => root.document.setTimeSignatureFrom(
                                          root.document.caretMeasure, numerator, denominator)
                        onKeyChosen: (fifths, minor) => root.document.setKeySignatureFrom(
                                         root.document.caretMeasure, fifths, minor)
                    }

                    // The tempo the measure starts with (ADR-0042), in the beat the
                    // song counts in there: a new one starts a tempo change, which
                    // the cross takes away again. On the first measure it is the
                    // song's tempo. A gradual change speeds up or slows down to the
                    // next tempo (ADR-0082).
                    FieldLabel {
                        text: qsTr("Tempo")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        MusicSymbol {
                            symbol: root.beatSymbol
                            size: 20
                            color: Theme.ink
                        }
                        Label {
                            text: "="
                            color: Theme.inkSoft
                        }
                        Stepper {
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Tempo")
                            from: 10
                            to: 999
                            value: root.tempo.bpm ?? 120
                            onValueModified: root.document.setTempoFrom(root.document.caretMeasure, value)
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: qsTr("Beats per minute from this measure on")
                        }
                    }
                    FieldLabel {
                        visible: root.tempo.first !== true
                        text: qsTr("Tempo change")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.tempo.first !== true
                        spacing: 6

                        Chip {
                            text: qsTr("Gradual")
                            on: root.tempo.gradual === true
                            tip: qsTr("Speed up or slow down to the next tempo change")
                            onClicked: root.document.setTempoGradual(root.document.caretMeasure, !on)
                        }
                        RemoveButton {
                            visible: root.tempo.own === true
                            tip: qsTr("Remove the tempo change")
                            onClicked: root.document.setTempoFrom(root.document.caretMeasure, 0)
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                    Label {
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        Layout.leftMargin: root.labelWidth + 6
                        text: qsTr("From this measure until the next change.")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    FieldLabel {
                        text: qsTr("Section")
                    }
                    Field {
                        Accessible.name: qsTr("Section")
                        Layout.fillWidth: true
                        text: root.document.caretSection
                        placeholderText: qsTr("Intro, Verse, Chorus…")
                        onEditingFinished: root.document.setSection(root.document.caretMeasure, text)
                    }
                }

                // Repeats: the barlines, how many times, the endings (ADR-0102 for
                // the measure repeat sign, which plays the one, or the two,
                // before it; taking it away writes out what it played).
                Part {
                    id: repeatsPart

                    title: qsTr("Repeats and endings")
                    summary: root.repeatSummary

                    FieldLabel {
                        text: qsTr("Repeat barlines")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Chip {
                            text: qsTr("Start")
                            on: root.repeats.start === true
                            onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                    start: !on
                                                                })
                        }
                        Chip {
                            text: qsTr("End")
                            on: (root.repeats.times ?? 0) >= 2
                            onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                    times: on ? 0 : 2
                                                                })
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                    FieldLabel {
                        text: qsTr("Times")
                    }
                    Stepper {
                        id: timesField

                        readonly property int times: Math.max(2, root.repeats.times ?? 2)

                        Layout.fillWidth: true
                        Accessible.name: qsTr("How many times")
                        enabled: (root.repeats.times ?? 0) >= 2
                        from: 2
                        to: 255
                        value: times
                        textFromValue: (value, locale) => qsTr("%1 times").arg(value)
                        onValueModified: {
                            root.document.setRepeats(root.document.caretMeasure, {
                                                         times: value
                                                     });
                            value = Qt.binding(() => timesField.times);
                        }
                    }
                    FieldLabel {
                        text: qsTr("Endings")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Repeater {
                            model: 8

                            delegate: Chip {
                                required property int index

                                readonly property int time: index + 1

                                implicitWidth: 26
                                text: qsTr("%1.").arg(time)
                                on: root.endings.indexOf(time) >= 0
                                onClicked: {
                                    const list = root.endings.filter(t => t !== time);
                                    if (!on) {
                                        list.push(time);
                                    }
                                    root.document.setRepeats(root.document.caretMeasure, {
                                                                 endings: list
                                                             });
                                }
                            }
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                    FieldLabel {
                        text: qsTr("Measure repeat")
                    }
                    Picker {
                        Layout.fillWidth: true
                        takesFocus: false
                        Accessible.name: qsTr("Measure repeat")
                        model: root.repeatNames
                        currentIndex: root.editor.caretRepeat
                        onActivated: index => root.editor.setMeasureRepeat(index)
                        ToolTip.visible: hovered && !popup.visible
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: qsTr("Play the measure, or the two measures, before this one: the sign takes the place of the music here")
                    }
                }

                // Signs and jumps: a sign that starts the measure and a direction
                // that ends it, each one or none, and a jump with where it goes.
                Part {
                    id: signsPart

                    open: false
                    title: qsTr("Signs and jumps")
                    summary: root.signSummary

                    FieldLabel {
                        text: qsTr("Sign")
                    }
                    Picker {
                        Layout.fillWidth: true
                        takesFocus: false
                        Accessible.name: qsTr("Sign")
                        model: [qsTr("None")].concat(root.signs.map(sign => sign.label))
                        currentIndex: root.chosenIn(root.signs)
                        onActivated: index => root.chooseIn(root.signs, index)
                    }
                    FieldLabel {
                        text: qsTr("Direction")
                    }
                    Picker {
                        Layout.fillWidth: true
                        takesFocus: false
                        Accessible.name: qsTr("Direction")
                        model: [qsTr("None")].concat(root.directions.map(sign => sign.label))
                        currentIndex: root.chosenIn(root.directions)
                        onActivated: index => root.chooseIn(root.directions, index)
                    }
                    FieldLabel {
                        text: qsTr("Jump")
                    }
                    Picker {
                        id: jumpField

                        Layout.fillWidth: true
                        takesFocus: false
                        Accessible.name: qsTr("Jump")
                        model: root.jumpNames
                        currentIndex: root.marks.jump ?? 0
                        onActivated: index => root.document.setNavigation(root.document.caretMeasure, {
                                                                              jump: index
                                                                          })
                    }
                    FieldLabel {
                        text: qsTr("After the jump")
                    }
                    Picker {
                        Layout.fillWidth: true
                        takesFocus: false
                        Accessible.name: qsTr("After the jump")
                        enabled: jumpField.currentIndex > 0
                        model: root.jumpThenNames
                        currentIndex: root.marks.jumpThen ?? 0
                        onActivated: index => root.document.setNavigation(root.document.caretMeasure, {
                                                                              jumpThen: index
                                                                          })
                    }
                }

                // The clef of the caret's staff (ADR-0087; a guitar keeps its octave
                // clefs, drums their own) and its tuning from this measure on
                // (ADR-0201): a preset with as many strings, until the next change;
                // the cross takes the change away. On the first measure it is the
                // staff's own.
                Part {
                    id: clefPart

                    visible: root.editor.caretClef >= 0 || root.tuning.fretted === true
                    open: false
                    title: qsTr("Clef and tuning")
                    summary: root.clefSummary

                    FieldLabel {
                        visible: root.editor.caretClef >= 0
                        text: qsTr("Clef")
                    }
                    Picker {
                        Layout.fillWidth: true
                        visible: root.editor.caretClef >= 0
                        takesFocus: false
                        Accessible.name: qsTr("Clef")
                        model: root.clefNames
                        currentIndex: root.editor.caretClef
                        onActivated: index => root.editor.setClef(index)
                        ToolTip.visible: hovered && !popup.visible
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: qsTr("The clef of this staff from this measure on")
                    }
                    FieldLabel {
                        visible: root.tuning.fretted === true
                        text: qsTr("Tuning")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.tuning.fretted === true
                        spacing: 6

                        Picker {
                            id: tuningField

                            Accessible.name: qsTr("Tuning")
                            // A tuning no preset has comes first, as the notes it plays.
                            readonly property string preset: root.tuning.preset ?? ""
                            readonly property var choices: (preset === "" ? [{
                                                                                 id: "",
                                                                                 name: root.tuning.notes ?? ""
                                                                             }] : []).concat(
                                                                root.document.tuningPresets.filter(
                                                                    choice => choice.notes.split(" ").length
                                                                    === root.tuning.strings))

                            Layout.fillWidth: true
                            takesFocus: false
                            model: choices
                            textRole: "name"
                            currentIndex: choices.findIndex(choice => choice.id === preset)
                            onActivated: index => {
                                const id = choices[index].id;
                                if (id !== "" && id !== preset)
                                    root.document.setCaretTuning(id, root.keepFrets);
                                currentIndex = Qt.binding(() => choices.findIndex(choice => choice.id
                                                                                  === preset));
                            }
                            ToolTip.visible: hovered && !popup.visible
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: qsTr("The tuning of this staff from this measure on")
                        }
                        RemoveButton {
                            visible: root.tuning.own === true
                            tip: qsTr("Remove the tuning change")
                            onClicked: root.document.setCaretTuning("", root.keepFrets)
                        }
                    }
                    // What a tuning change keeps: the sound or the frets.
                    FieldLabel {
                        visible: root.tuning.fretted === true
                        text: qsTr("Retuning keeps")
                    }
                    SegmentedControl {
                        visible: root.tuning.fretted === true
                        labels: [qsTr("the sound"), qsTr("the frets")]
                        currentIndex: root.keepFrets ? 1 : 0
                        onActivated: index => root.keepFrets = index === 1
                    }
                }

                // The triplet feel (ADR-0104): how the measure plays its pairs of
                // eighths or sixteenths, drawn above the staff where it changes; and
                // the barline that closes the measure, where a double one ends a
                // section (ADR-0103).
                Part {
                    id: swingPart

                    open: false
                    title: qsTr("Swing and barline")
                    summary: root.swingSummary

                    FieldLabel {
                        text: qsTr("Swing")
                    }
                    Picker {
                        Layout.fillWidth: true
                        takesFocus: false
                        Accessible.name: qsTr("Swing")
                        model: root.swingNames
                        currentIndex: root.document.caretTripletFeel
                        onActivated: index => root.document.setTripletFeelFrom(root.document.caretMeasure,
                                                                               index)
                        ToolTip.visible: hovered && !popup.visible
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: qsTr("Play pairs of eighths or sixteenths long and short, as in a shuffle")
                    }
                    FieldLabel {
                        text: qsTr("Barline")
                    }
                    RowLayout {
                        Layout.fillWidth: true

                        Chip {
                            text: qsTr("Double")
                            on: root.repeats.doubleBar === true
                            tip: qsTr("Close this measure with a double barline, as at the end of a section")
                            onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                    doubleBar: !on
                                                                })
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                }
            }
        }

        // What changes the song's measures, always within reach.
        ColumnLayout {
            id: footer

            Layout.fillWidth: true
            Layout.rightMargin: root.gutter
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Theme.line
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                TextButton {
                    text: qsTr("Insert before")
                    onClicked: root.document.insertMeasure(false)
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: KeyMap.tip(qsTr("An empty measure before this one"),
                                             KeyMap.labels["edit.insertMeasure"] ?? "")
                }
                TextButton {
                    text: qsTr("Insert after")
                    onClicked: root.document.insertMeasure(true)
                }
                Item {
                    Layout.fillWidth: true
                }
                TextButton {
                    enabled: root.document.measureCount > 1
                    kind: "danger"
                    text: qsTr("Delete")
                    onClicked: root.document.removeMeasure()
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: KeyMap.tip(qsTr("Delete this measure from every track"),
                                             KeyMap.labels["edit.deleteMeasure"] ?? "")
                }
            }
        }
    }
}
