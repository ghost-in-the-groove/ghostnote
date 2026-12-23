// SPDX-License-Identifier: AGPL-3.0-or-later
// The caret's measure, split into two clear groups: Measure settings (time,
// key, clef, tuning, tempo, swing and closing barline) and Structure & repeats
// (measure repeats/simile, repeat signs, alternate endings, sections and
// navigation signs/jumps). Each group states its track vs global scope and
// affected measure or range. The header and footer stay put while the parts
// between them scroll.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    signal nameSectionRequested()
    signal batchRequested()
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
    RetuneDialog {
        id: confirmation
        document: root.document
    }
    // The beat as a metronome mark of the music font, dotted when it is.
    readonly property string beatSymbol: {
        const notes = {
            "1": "\uECA2",
            "2": "\uECA3",
            "4": "\uECA5",
            "8": "\uECA7",
            "16": "\uECA9",
            "32": "\uECAB"
        };
        return (notes[tempo.beat] ?? "\uECA5") + (tempo.dotted === true ? "\uECB7" : "");
    }
    readonly property string clefSymbol: {
        switch (editor.caretClef) {
        case 0:
            return "\uE050";
        case 1:
            return "\uE062";
        case 2:
        case 3:
            return "\uE05C";
        default:
            return "";
        }
    }
    readonly property string signSymbol: {
        if (marks.segno === true || marks.segnoSegno === true)
            return "\uE047";
        if (marks.coda === true || marks.doubleCoda === true)
            return "\uE048";
        return "";
    }
    readonly property string currentTrackName: {
        const idx = document.caretTrack;
        const names = document.trackNames ?? [];
        if (idx >= 0 && idx < names.length && names[idx].length > 0)
            return names[idx];
        return qsTr("Current staff");
    }
    /// One width for the name of every field, in every part.
    readonly property real labelWidth: Math.min(118, width * 0.27)
    /// The room kept at the right of the parts for the scroll bar.
    readonly property real gutter: 12
    /// The room the view leaves it, top to bottom.
    readonly property real room: (parent ? parent.height : 640) - 16 - topPadding - bottomPadding
    /// Several measures are selected: what is edited here is the caret's only.
    readonly property bool selecting: document.hasSelection
                                      && document.selectionLast > document.selectionFirst
    /// The kind of printed symbol that opened the popup ("time", "key", "clef",
    /// "tempo", "section"), or "" when opened for the caret's measure.
    property string focusedKind: ""
    /// The 0-based measure where a clicked symbol was drawn when different from
    /// the starting measure it edits (`caretMeasure`), or -1 otherwise.
    property int shownMeasure: -1
    property var pendingScrollPart: null

    function scrollToPart(part) {
        if (!part || scroller.contentHeight <= scroller.height)
            return;
        const top = part.mapToItem(fields, 0, 0).y;
        const maxY = Math.max(0, scroller.contentHeight - scroller.height);
        scroller.contentY = Math.max(0, Math.min(maxY, top));
    }

    /// Focuses and expands the section matching a clicked printed symbol.
    function focusFor(kind: string, symbol: var): void {
        focusedKind = kind ?? "";
        shownMeasure = (symbol && symbol.shown !== undefined) ? symbol.shown : -1;
        if (focusedKind === "time" || focusedKind === "key" || focusedKind === "tempo") {
            timeKeyTempoPart.open = true;
            pendingScrollPart = timeKeyTempoPart;
            scroller.contentY = 0;
        } else if (focusedKind === "clef") {
            clefPart.open = true;
            pendingScrollPart = clefPart;
        } else if (focusedKind === "section") {
            sectionPart.open = true;
            pendingScrollPart = sectionPart;
            sectionField.forceActiveFocus();
        } else {
            pendingScrollPart = null;
            scroller.contentY = 0;
        }
        if (opened && pendingScrollPart)
            Qt.callLater(() => root.scrollToPart(root.pendingScrollPart));
    }

    function sameMeasureLength(a: int, b: int): bool {
        if (a < 0 || b < 0 || a >= document.measureCount || b >= document.measureCount)
            return false;
        const sa = document.signatureAt(a);
        const sb = document.signatureAt(b);
        if (sa.numerator === undefined || sb.numerator === undefined)
            return false;
        return sa.numerator * sb.denominator === sb.numerator * sa.denominator;
    }

    readonly property bool canRepeat1: document.caretMeasure >= 1
                                       && document.caretMeasure < document.measureCount
                                       && sameMeasureLength(document.caretMeasure,
                                                            document.caretMeasure - 1)
    readonly property bool canRepeat2: document.caretMeasure >= 2
                                       && document.caretMeasure + 1 < document.measureCount
                                       && sameMeasureLength(document.caretMeasure,
                                                            document.caretMeasure - 2)
                                       && sameMeasureLength(document.caretMeasure + 1,
                                                            document.caretMeasure - 1)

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
    readonly property var repeatNames: [qsTr("None"), qsTr("1 measure"), qsTr("2 measures")]

    // What each part sets, in a line, for when it is folded.
    readonly property string timeSummary: {
        const parts = [document.caretTimeNumerator + "/" + document.caretTimeDenominator];
        const tonic = (document.caretKeyMinor ? signatures.minorTonics : signatures.majorTonics)[
                          document.caretKeyFifths + 7] ?? "";
        parts.push(document.caretKeyMinor ? qsTr("%1 minor").arg(tonic) : tonic);
        parts.push(qsTr("%1 bpm").arg(tempo.bpm ?? 120));
        return parts.join("  ·  ");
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
    readonly property string simileSummary: editor.caretRepeat > 0
                                            ? repeatNames[editor.caretRepeat] : qsTr("None")
    readonly property string repeatSummary: {
        const parts = [];
        if (repeats.start === true)
            parts.push(qsTr("Start"));
        if ((repeats.times ?? 0) >= 2)
            parts.push(qsTr("End ×%1").arg(repeats.times));
        if (endings.length > 0)
            parts.push(qsTr("Endings %1").arg(endings.join(", ")));
        return parts.length > 0 ? parts.join("  ·  ") : qsTr("None");
    }
    readonly property string sectionSummary: document.caretSection.length > 0
                                             ? document.caretSection : qsTr("None")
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
    component FieldLabel: PlainLabel {
        Layout.preferredWidth: root.labelWidth
        Layout.maximumWidth: root.labelWidth
        Layout.alignment: Qt.AlignVCenter
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
    }

    // A chip carrying a line icon or a music-font glyph beside its label.
    component SymbolChip: Chip {
        id: symbolChip

        property string iconPath: ""
        property string musicSymbol: ""
        property real symbolSize: 18
        property bool applied: false
        readonly property bool proposing: enabled && (hovered || visualFocus) && !applied
        onHoveredChanged: applied = false
        onVisualFocusChanged: applied = false
        onClicked: applied = true

        implicitWidth: Math.ceil(chipContent.implicitWidth) + 2 * sidePadding
        // In the middle of the chip, with the same room either side.
        contentItem: Item {
            implicitWidth: chipContent.implicitWidth
            implicitHeight: chipContent.implicitHeight

            RowLayout {
                id: chipContent

                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.width)
                spacing: 5

                Item {
                    visible: symbolChip.iconPath.length > 0 || symbolChip.musicSymbol.length > 0
                    implicitWidth: 16
                    implicitHeight: 16
                    Layout.alignment: Qt.AlignVCenter

                    Icon {
                        anchors.centerIn: parent
                        visible: symbolChip.iconPath.length > 0
                        width: 15
                        height: 15
                        path: symbolChip.iconPath
                        color: symbolChip.on ? Theme.accentInk : Theme.ink
                    }
                    MusicSymbol {
                        anchors.centerIn: parent
                        visible: symbolChip.iconPath.length === 0 && symbolChip.musicSymbol.length > 0
                        symbol: symbolChip.musicSymbol
                        size: symbolChip.symbolSize
                        color: symbolChip.on ? Theme.accentInk : Theme.ink
                    }
                }

                PlainLabel {
                    tells: symbolChip.tip.length === 0
                    text: symbolChip.text
                    font.pixelSize: symbolChip.fontSize
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: symbolChip.on ? Theme.accentInk : Theme.ink
                }
            }
        }
    }

    // A top-level card framing either Measure settings or Structure & repeats.
    component SectionGroup: Rectangle {
        id: group

        property string title
        property string scopeTag
        property string iconPath: ""
        property string headerObjectName: ""
        default property alias body: groupBody.data

        Layout.fillWidth: true
        implicitHeight: groupColumn.implicitHeight + 20
        radius: Theme.radiusCard
        color: "transparent"
        border.width: 1
        border.color: Theme.line

        ColumnLayout {
            id: groupColumn

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 10
            spacing: 6

            RowLayout {
                objectName: group.headerObjectName
                Layout.fillWidth: true
                spacing: 6

                Icon {
                    visible: group.iconPath.length > 0
                    width: 15
                    height: 15
                    path: group.iconPath
                    color: Theme.inkSoft
                    Layout.alignment: Qt.AlignVCenter
                }

                PlainLabel {
                    Layout.fillWidth: true
                    text: group.title
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.Bold
                    color: Theme.ink
                    elide: Text.ElideRight
                }

                Label {
                    visible: group.scopeTag.length > 0
                    text: group.scopeTag
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    Layout.alignment: Qt.AlignTop
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Theme.line
            }

            ColumnLayout {
                id: groupBody

                Layout.fillWidth: true
                spacing: 4
            }
        }
    }

    // A collapsible part inside a group: its name and, folded, a line of what it
    // sets; open, a scope/range note and a two-column grid of fields.
    component Part: ColumnLayout {
        id: part

        property string title
        property string summary
        property string scopeText: ""
        property bool open: true
        property bool first: false
        property bool highlighted: false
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

            objectName: part.objectName.length > 0 ? part.objectName + "Header" : ""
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
                color: head.hovered ? Theme.hover
                       : part.highlighted ? Qt.alpha(Theme.accent, 0.14) : "transparent"
                border.width: head.visualFocus ? 2 : (part.highlighted ? 1 : 0)
                border.color: head.visualFocus ? Theme.accentInk : Theme.accent
            }

            contentItem: RowLayout {
                spacing: 8

                ColumnLayout {
                    id: headText

                    Layout.fillWidth: true
                    Layout.leftMargin: 4
                    spacing: 0

                    PlainLabel {
                        Layout.fillWidth: true
                        text: part.title
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    PlainLabel {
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
            Layout.bottomMargin: 4
            visible: part.open
            columns: 2
            columnSpacing: 6
            rowSpacing: 8

            PlainLabel {
                objectName: part.objectName.length > 0 ? part.objectName + "Scope" : ""
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.leftMargin: 4
                visible: part.scopeText.length > 0
                text: part.scopeText
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                wrapMode: Text.Wrap
            }
        }
    }

    // A button with a cross that takes a change away.
    component RemoveButton: IconButton {
        implicitWidth: Theme.toolSmall
        implicitHeight: Theme.toolSmall
        padding: 6
        iconPath: Icons.close
    }

    width: Math.max(0, Math.min(Theme.scaled(432), (parent?.width ?? 460) - 16))
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    onOpened: {
        if (pendingScrollPart)
            Qt.callLater(() => root.scrollToPart(root.pendingScrollPart));
    }
    onClosed: pendingScrollPart = null

    contentItem: ColumnLayout {
        id: frame

        spacing: 8

        RowLayout {
            id: header

            Layout.fillWidth: true

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1

                PlainLabel {
                    objectName: "measurePopupTitle"
                    Layout.fillWidth: true
                    text: qsTr("Measure %1").arg(root.document.caretMeasure + 1)
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }
                PlainLabel {
                    objectName: "measurePopupScopeSummary"
                    Layout.fillWidth: true
                    text: qsTr("Staff: %1 · Measure %2 of %3").arg(root.currentTrackName)
                              .arg(root.document.caretMeasure + 1).arg(root.document.measureCount)
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                }
                Label {
                    objectName: "measurePopupSymbolNote"
                    Layout.fillWidth: true
                    visible: root.shownMeasure >= 0 && root.shownMeasure !== root.document.caretMeasure
                    text: qsTr("Shown at measure %1; applies from measure %2.")
                              .arg(root.shownMeasure + 1).arg(root.document.caretMeasure + 1)
                    font.pixelSize: Theme.fontCaption
                    color: Theme.accentInk
                    wrapMode: Text.Wrap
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

        MeasureSample {
            id: sample

            objectName: "measurePreview"
            Layout.fillWidth: true
            visible: root.room >= Theme.scaled(330)
            numerator: signatures.proposedNumerator
            denominator: signatures.proposedDenominator
            fifths: signatures.proposedFifths
            clef: clefPicker.popup.visible && clefPicker.highlightedIndex >= 0
                  ? clefPicker.highlightedIndex : root.editor.caretClef
            bpm: tempoField.value
            beatSymbol: root.beatSymbol
            section: sectionField.text
            detail: {
                const count = root.document.measureCount;
                if (deleteButton.enabled && (deleteButton.hovered || deleteButton.visualFocus))
                    return qsTr("%1 → %2 measures").arg(count).arg(count - 1);
                if (insertBefore.hovered || insertBefore.visualFocus || insertAfter.hovered || insertAfter.visualFocus)
                    return qsTr("%1 → %2 measures").arg(count).arg(count + 1);
                for (const field of [swingField, signField, directionField, jumpField, afterField]) {
                    if (field.popup.visible && field.highlightedIndex >= 0)
                        return field.textAt(field.highlightedIndex);
                }
                if (tuningField.popup.visible)
                    return tuningField.choices[tuningField.highlightedIndex]?.notes || root.tuning.notes || "";
                if (endRepeat && (timesField.activeFocus || timesField.hovered || repeatEnd.proposing))
                    return "×" + timesField.value;
                return signatures.proposedKey;
            }
            pending: numerator !== signatures.numerator || denominator !== signatures.denominator
                     || fifths !== signatures.fifths || clef !== root.editor.caretClef
                     || signatures.minor !== signatures.proposedMinor
                     || doubleBar !== doubleChip.on || startRepeat !== repeatStart.on || endRepeat !== repeatEnd.on
                     || simile !== root.editor.caretRepeat
                     || section !== root.document.caretSection
            doubleBar: doubleChip.proposing !== doubleChip.on
            startRepeat: repeatStart.proposing !== repeatStart.on
            endRepeat: repeatEnd.proposing !== repeatEnd.on
            simile: ownMusic.proposing ? 0 : oneMeasure.proposing ? 1 : twoMeasures.proposing ? 2
                    : root.editor.caretRepeat
        }

        SegmentedControl {
            id: navigation

            visible: root.room >= Theme.scaled(420)
            Layout.alignment: Qt.AlignHCenter
            labels: [qsTr("General"), qsTr("Staff"), qsTr("Structure")]
            enabledChoices: [true, clefPart.visible, true]
            sidePadding: root.width < Theme.scaled(350) ? 6 : 12
            currentIndex: scroller.contentY + 2 >= structureGroup.y ? 2
                          : clefPart.visible && scroller.contentY + 2 >= clefPart.mapToItem(fields, 0, 0).y ? 1 : 0
            onActivated: index => {
                if (index === 1)
                    clefPart.open = true;
                Qt.callLater(() => root.scrollToPart(index === 0 ? settingsGroup
                                                     : index === 1 ? clefPart : structureGroup));
            }
        }

        Flickable {
            id: scroller

            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(96, Math.min(fields.implicitHeight, root.room - header.implicitHeight
                                                          - footer.implicitHeight - 2 * frame.spacing
                                                          - (sample.visible ? sample.implicitHeight + frame.spacing : 0)
                                                          - (navigation.visible ? navigation.implicitHeight + frame.spacing : 0)))
            contentWidth: width
            contentHeight: fields.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            clip: contentHeight > height

            ScrollBar.vertical: Scroll {}

            ColumnLayout {
                id: fields

                width: scroller.width - root.gutter
                spacing: 10

                // ---- 1. Measure settings -------------------------------------
                SectionGroup {
                    id: settingsGroup
                    objectName: "measureSettingsGroup"
                    headerObjectName: "measureSettingsHeader"
                    iconPath: Icons.measure
                    title: qsTr("Measure settings")

                    // Time, key and tempo.
                    Part {
                        id: timeKeyTempoPart

                        objectName: "timeKeyTempoPart"
                        first: true
                        highlighted: root.focusedKind === "time" || root.focusedKind === "key"
                                     || root.focusedKind === "tempo"
                        title: qsTr("Time, key and tempo")
                        summary: root.timeSummary
                        scopeText: qsTr("Scope: All tracks · From measure %1 until the next change.")
                                       .arg(root.document.caretMeasure + 1)

                        SignatureFields {
                            id: signatures

                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            labelWidth: root.labelWidth
                            showIcons: true
                            numerator: root.document.caretTimeNumerator
                            denominator: root.document.caretTimeDenominator
                            fifths: root.document.caretKeyFifths
                            minor: root.document.caretKeyMinor
                            onTimeChosen: (numerator, denominator) => root.document.setTimeSignatureFrom(
                                              root.document.caretMeasure, numerator, denominator)
                            onKeyChosen: (fifths, minor) => root.document.setKeySignatureFrom(
                                             root.document.caretMeasure, fifths, minor)
                        }

                        // The tempo the measure starts with (ADR-0042), in the
                        // beat the song counts in there.
                        FieldLabel {
                            text: qsTr("Tempo")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Item { Layout.fillWidth: true }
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
                                id: tempoField
                                objectName: "tempoStepper"
                                Layout.preferredWidth: Theme.scaled(114)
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
                                objectName: "tempoGradualChip"
                                text: qsTr("Gradual")
                                on: root.tempo.gradual === true
                                tip: qsTr("Speed up or slow down to the next tempo change")
                                onClicked: root.document.setTempoGradual(root.document.caretMeasure, !on)
                            }
                            RemoveButton {
                                objectName: "tempoRemoveButton"
                                visible: root.tempo.own === true
                                tip: qsTr("Remove the tempo change")
                                onClicked: root.document.setTempoFrom(root.document.caretMeasure, 0)
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                        }
                    }

                    // The clef of the caret's staff (ADR-0087) and its tuning
                    // from this measure on (ADR-0201).
                    Part {
                        id: clefPart

                        objectName: "clefTuningPart"
                        visible: root.editor.caretClef >= 0 || root.tuning.fretted === true
                        open: false
                        highlighted: root.focusedKind === "clef"
                        title: qsTr("Clef and tuning")
                        summary: root.clefSummary
                        scopeText: qsTr("Scope: %1 only · From measure %2 until the next change.")
                                       .arg(root.currentTrackName).arg(root.document.caretMeasure + 1)

                        FieldLabel {
                            visible: root.editor.caretClef >= 0
                            text: qsTr("Clef")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            visible: root.editor.caretClef >= 0
                            spacing: 6

                            Item {
                                implicitWidth: 18
                                implicitHeight: 18
                                Layout.alignment: Qt.AlignVCenter

                                MusicSymbol {
                                    objectName: "clefSymbol"
                                    anchors.centerIn: parent
                                    symbol: root.clefSymbol
                                    size: 20
                                    color: Theme.ink
                                }
                            }
                            Item { Layout.fillWidth: true }
                            Picker {
                                id: clefPicker
                                objectName: "clefPicker"
                                Layout.preferredWidth: Theme.scaled(112)
                                takesFocus: false
                                Accessible.name: qsTr("Clef")
                                model: root.clefNames
                                currentIndex: root.editor.caretClef
                                onActivated: index => root.editor.setClef(index)
                                ToolTip.visible: hovered && !popup.visible && !nameCut
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: qsTr("The clef of this staff from this measure on")
                            }
                        }
                        FieldLabel {
                            visible: root.tuning.fretted === true
                            text: qsTr("Tuning")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            visible: root.tuning.fretted === true
                            spacing: 6

                            Icon {
                                width: 16
                                height: 16
                                path: Icons.tuning
                                color: Theme.inkSoft
                                Layout.alignment: Qt.AlignVCenter
                            }
                            TuningPicker {
                                id: tuningField
                                objectName: "tuningPicker"
                                Layout.fillWidth: true
                                Layout.maximumWidth: Theme.scaled(220)
                                presets: root.document.tuningPresets
                                family: root.tuning.family ?? ""
                                preset: root.tuning.preset ?? ""
                                notes: root.tuning.notes ?? ""
                                fixedStrings: true
                                onSelected: tuning => confirmation.request(tuning, 0, root.keepFrets)
                                ToolTip.visible: hovered && !popup.visible && !nameCut
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: qsTr("The tuning of this staff from this measure on")
                            }
                            RemoveButton {
                                objectName: "removeTuningButton"
                                visible: root.tuning.own === true
                                tip: qsTr("Remove the tuning change")
                                onClicked: confirmation.request("", 0, root.keepFrets)
                            }
                        }
                        // What a tuning change keeps: the sound or the frets.
                        FieldLabel {
                            visible: root.tuning.fretted === true
                            text: qsTr("Keep unchanged")
                        }
                        SegmentedControl {
                            objectName: "tuningKeepControl"
                            visible: root.tuning.fretted === true
                            labels: [qsTr("Pitches"), qsTr("Fret positions")]
                            sidePadding: 6
                            hints: [qsTr("Keep the sound and adjust the frets."),
                                    qsTr("Keep the fingering and change the sound.")]
                            currentIndex: root.keepFrets ? 1 : 0
                            onActivated: index => root.keepFrets = index === 1
                        }
                        PlainLabel {
                            objectName: "tuningRangeLabel"
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            Layout.leftMargin: root.labelWidth + 6
                            visible: root.tuning.fretted === true
                            text: root.tuning.first === true
                                  ? qsTr("Staff tuning of %1 from measure 1 (%2).")
                                        .arg(root.currentTrackName).arg(root.tuning.notes ?? "")
                                  : qsTr("Applies to %1 from measure %2 until the next tuning change.")
                                        .arg(root.currentTrackName).arg(root.document.caretMeasure + 1)
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                            wrapMode: Text.Wrap
                        }
                    }

                    // The triplet feel (ADR-0104) and closing barline style (ADR-0103).
                    Part {
                        id: swingPart

                        objectName: "swingBarlinePart"
                        open: false
                        title: qsTr("Swing and barline")
                        summary: root.swingSummary
                        scopeText: qsTr("Scope: All tracks · Swing from measure %1 until next change; barline closes measure %1.")
                                       .arg(root.document.caretMeasure + 1)

                        FieldLabel {
                            text: qsTr("Swing")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Item {
                                implicitWidth: 18
                                implicitHeight: 18
                                Layout.alignment: Qt.AlignVCenter

                                MusicSymbol {
                                    anchors.centerIn: parent
                                    symbol: "\uE1F2"
                                    size: 16
                                    color: Theme.ink
                                }
                            }
                            Picker {
                                id: swingField
                                objectName: "swingPicker"
                                Layout.fillWidth: true
                                Layout.maximumWidth: Theme.scaled(198)
                                takesFocus: false
                                Accessible.name: qsTr("Swing")
                                model: root.swingNames
                                currentIndex: root.document.caretTripletFeel
                                onActivated: index => root.document.setTripletFeelFrom(
                                                 root.document.caretMeasure, index)
                                ToolTip.visible: hovered && !popup.visible && !nameCut
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: qsTr("Play pairs of eighths or sixteenths long and short, as in a shuffle")
                            }
                        }
                        FieldLabel {
                            text: qsTr("Barline style")
                        }
                        RowLayout {
                            Layout.fillWidth: true

                            SymbolChip {
                                id: doubleChip
                                objectName: "doubleBarChip"
                                iconPath: Icons.doubleBar
                                text: qsTr("Double barline")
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

                // ---- 2. Structure & repeats ----------------------------------
                SectionGroup {
                    id: structureGroup
                    objectName: "structureRepeatsGroup"
                    headerObjectName: "structureRepeatsHeader"
                    iconPath: Icons.wholeSong
                    title: qsTr("Structure & repeats")

                    // Measure repeat (simile): plays the measure, or two measures,
                    // before this one on the caret's staff (ADR-0102).
                    Part {
                        id: similePart

                        objectName: "measureRepeatPart"
                        first: true
                        title: qsTr("Measure repeat (simile)")
                        summary: root.simileSummary
                        scopeText: qsTr("Scope: %1 only · Measure %2.")
                                       .arg(root.currentTrackName).arg(root.document.caretMeasure + 1)

                        FieldLabel {
                            text: qsTr("Simile sign")
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6

                            SymbolChip {
                                id: ownMusic
                                objectName: "measureRepeatNoneChip"
                                text: qsTr("None")
                                Accessible.name: qsTr("Measure repeat: None")
                                on: root.editor.caretRepeat === 0
                                tip: qsTr("Play this measure's own music; clears any simile sign")
                                onClicked: root.editor.setMeasureRepeat(0)
                            }
                            SymbolChip {
                                id: oneMeasure
                                objectName: "measureRepeat1Chip"
                                musicSymbol: "\uE500"
                                symbolSize: 20
                                text: qsTr("1 measure")
                                Accessible.name: qsTr("Measure repeat: 1 measure")
                                enabled: root.canRepeat1 || root.editor.caretRepeat === 1
                                on: root.editor.caretRepeat === 1
                                tip: qsTr("Repeat the preceding measure on this staff")
                                onClicked: root.editor.setMeasureRepeat(1)
                            }
                            SymbolChip {
                                id: twoMeasures
                                objectName: "measureRepeat2Chip"
                                musicSymbol: "\uE501"
                                symbolSize: 22
                                text: qsTr("2 measures")
                                Accessible.name: qsTr("Measure repeat: 2 measures")
                                enabled: root.canRepeat2 || root.editor.caretRepeat === 2
                                on: root.editor.caretRepeat === 2
                                tip: qsTr("Repeat the two preceding measures across two measures on this staff")
                                onClicked: root.editor.setMeasureRepeat(2)
                            }
                        }
                        PlainLabel {
                            objectName: "measureRepeatRangeLabel"
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            Layout.leftMargin: root.labelWidth + 6
                            text: {
                                const m = root.document.caretMeasure;
                                if (root.editor.caretRepeat === 1)
                                    return qsTr("Plays measure %1 again in measure %2 on %3; clearing writes out its notes.")
                                        .arg(m).arg(m + 1).arg(root.currentTrackName);
                                if (root.editor.caretRepeat === 2)
                                    return qsTr("Repeats two preceding measures on %1; clearing writes out their notes.")
                                        .arg(root.currentTrackName);
                                if (m === 0)
                                    return qsTr("Available from measure 2 on %1.")
                                        .arg(root.currentTrackName);
                                if (!root.canRepeat1)
                                    return qsTr("Needs matching measure lengths on %1.")
                                        .arg(root.currentTrackName);
                                if (!root.canRepeat2)
                                    return qsTr("1-measure repeat copies measure %1 on %2.")
                                        .arg(m).arg(root.currentTrackName);
                                return qsTr("Repeats measure %1, or measures %2–%3, on %4.")
                                    .arg(m).arg(m - 1).arg(m).arg(root.currentTrackName);
                            }
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                            wrapMode: Text.Wrap
                        }
                    }

                    // Repeat barlines, repeat count and alternate endings.
                    Part {
                        id: repeatsPart

                        objectName: "repeatsPart"
                        title: qsTr("Repeat signs and alternate endings")
                        summary: root.repeatSummary
                        scopeText: qsTr("Scope: All tracks · Measure %1.")
                                       .arg(root.document.caretMeasure + 1)

                        FieldLabel {
                            text: qsTr("Repeat signs")
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6

                            SymbolChip {
                                id: repeatStart
                                objectName: "repeatStartChip"
                                iconPath: Icons.repeatStart
                                text: qsTr("Start")
                                Accessible.name: qsTr("Repeat start")
                                on: root.repeats.start === true
                                tip: qsTr("Open a repeated passage at this measure")
                                onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                        start: !on
                                                                    })
                            }
                            SymbolChip {
                                id: repeatEnd
                                objectName: "repeatEndChip"
                                iconPath: Icons.repeatEnd
                                text: qsTr("End")
                                Accessible.name: qsTr("Repeat end")
                                on: (root.repeats.times ?? 0) >= 2
                                tip: qsTr("Close a repeated passage at this measure")
                                onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                        times: on ? 0 : 2
                                                                    })
                            }
                        }
                        FieldLabel {
                            text: qsTr("Times")
                        }
                        Stepper {
                            id: timesField

                            readonly property int times: Math.max(2, root.repeats.times ?? 2)

                            objectName: "repeatTimesStepper"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(148)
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
                            text: qsTr("Alternate endings")
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 3

                            Repeater {
                                model: 8

                                delegate: Chip {
                                    required property int index

                                    readonly property int time: index + 1

                                    objectName: "endingChip" + time
                                    implicitWidth: 28
                                    text: qsTr("%1.").arg(time)
                                    Accessible.name: qsTr("Ending %1").arg(time)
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
                        }
                    }

                    // Named section starting at this measure.
                    Part {
                        id: sectionPart

                        objectName: "sectionPart"
                        highlighted: root.focusedKind === "section"
                        title: qsTr("Section")
                        summary: root.sectionSummary
                        scopeText: qsTr("Scope: All tracks · Starts at measure %1.")
                                       .arg(root.document.caretMeasure + 1)

                        TextButton {
                            visible: root.document.hasSelection
                            text: qsTr("Name selected passage…")
                            onClicked: {
                                root.close();
                                root.nameSectionRequested();
                            }
                        }
                        FieldLabel {
                            text: qsTr("Section name")
                        }
                        Field {
                            id: sectionField

                            objectName: "sectionField"
                            Accessible.name: qsTr("Section")
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(190)
                            text: root.document.caretSection
                            placeholderText: qsTr("Intro, Verse, Chorus…")
                            onEditingFinished: root.document.setSection(root.document.caretMeasure,
                                                                        text)
                        }
                    }

                    // Navigation signs and jumps (ADR-0049).
                    Part {
                        id: signsPart

                        objectName: "signsPart"
                        open: false
                        title: qsTr("Signs and jumps")
                        summary: root.signSummary
                        scopeText: qsTr("Scope: All tracks · Measure %1.")
                                       .arg(root.document.caretMeasure + 1)

                        FieldLabel {
                            text: qsTr("Sign")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Item {
                                visible: root.signSymbol.length > 0
                                implicitWidth: 18
                                implicitHeight: 18
                                Layout.alignment: Qt.AlignVCenter

                                MusicSymbol {
                                    anchors.centerIn: parent
                                    symbol: root.signSymbol
                                    size: 18
                                    color: Theme.ink
                                }
                            }
                            Picker {
                                id: signField
                                objectName: "navigationSignPicker"
                                Layout.fillWidth: true
                                Layout.maximumWidth: Theme.scaled(150)
                                takesFocus: false
                                Accessible.name: qsTr("Sign")
                                model: [qsTr("None")].concat(root.signs.map(sign => sign.label))
                                currentIndex: root.chosenIn(root.signs)
                                onActivated: index => root.chooseIn(root.signs, index)
                            }
                        }
                        FieldLabel {
                            text: qsTr("Direction")
                        }
                        Picker {
                            id: directionField
                            objectName: "navigationDirectionPicker"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(170)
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

                            objectName: "navigationJumpPicker"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(136)
                            takesFocus: false
                            Accessible.name: qsTr("Jump")
                            model: root.jumpNames
                            currentIndex: root.marks.jump ?? 0
                            onActivated: index => root.document.setNavigation(
                                             root.document.caretMeasure, {
                                                 jump: index
                                             })
                        }
                        FieldLabel {
                            text: qsTr("After the jump")
                        }
                        Picker {
                            id: afterField
                            objectName: "navigationJumpThenPicker"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(170)
                            takesFocus: false
                            Accessible.name: qsTr("After the jump")
                            enabled: jumpField.currentIndex > 0
                            model: root.jumpThenNames
                            currentIndex: root.marks.jumpThen ?? 0
                            onActivated: index => root.document.setNavigation(
                                             root.document.caretMeasure, {
                                                 jumpThen: index
                                             })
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

            GridLayout {
                Layout.fillWidth: true
                readonly property bool narrow: width < insertBefore.implicitWidth + insertAfter.implicitWidth
                                               + more.implicitWidth + deleteButton.implicitWidth + 24
                columns: narrow ? 2 : 5
                columnSpacing: 6
                rowSpacing: 4

                TextButton {
                    id: insertBefore
                    objectName: "insertBeforeButton"
                    text: qsTr("Insert before")
                    onClicked: root.document.insertMeasure(false)
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: KeyMap.tip(qsTr("An empty measure before this one"),
                                             KeyMap.labels["edit.insertMeasure"] ?? "")
                }
                TextButton {
                    id: insertAfter
                    objectName: "insertAfterButton"
                    text: qsTr("Insert after")
                    onClicked: root.document.insertMeasure(true)
                }
                Item {
                    visible: !parent.narrow
                    Layout.fillWidth: true
                }
                TextButton {
                    id: more
                    text: qsTr("More…")
                    Accessible.name: qsTr("Insert several measures")
                    onClicked: {
                        root.close();
                        root.batchRequested();
                    }
                }
                TextButton {
                    id: deleteButton
                    objectName: "deleteMeasureButton"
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
