// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property CaretEditor editor
    required property AudioController sound
    required property bool remember
    property var contextInfo: ({})
    property int mode: 0
    property var frets: []
    property var keys: []
    property var matches: []
    property string notice
    property string originalShape
    property string pointedShape
    property bool useOriginal: false
    readonly property string symbol: finder.resolved ? finder.query.trim() : ""
    readonly property bool ready: symbol.length > 0 && !delay.running && !positions.searching
                                  && positions.preview.hasSelection === true && positions.preview.chordSymbol === symbol
    readonly property string shape: useOriginal ? originalShape : ready && positions.preview.fretted
                                      ? (cards.currentItem?.shapeText ?? "") : ""

    function start(initial: string) {
        contextInfo = input.begin(editor.document);
        mode = 0;
        frets = Array(contextInfo.strings ?? 0).fill(-1);
        keys = [];
        shapeEntry.text = "";
        board.first = 1;
        keysView.base = 48;
        library.query = "";
        matches = [];
        choose(initial || contextInfo.atBeat?.[0]?.name || "C");
        open();
    }

    function choose(name, fingering) {
        fingering = fingering ?? "";
        finder.setQuery(name);
        notice = "";
        originalShape = fingering;
        useOriginal = fingering.length > 0;
    }

    function identify() {
        matches = mode === 1 ? input.fromStrings(frets) : input.fromKeys(keys);
        chooseMatch(matches[0]);
    }

    function chooseMatch(match) {
        choose(match?.name ?? "", mode === 1 && match?.exact ? shapeEntry.text : "");
    }

    function setFrets(values) {
        frets = values;
        shapeEntry.text = values.map(v => v < 0 ? "x" : v).join(" ");
        identify();
    }

    function insert(diagram: bool) {
        const result = editor.insertChordSymbol(symbol, diagram, diagram ? shape : "", 0,
                                                editor.caretChord.length > 0);
        if (result.applied)
            close();
        else
            notice = qsTr("Cannot insert here. Check the beat and fingering.");
    }

    objectName: "chordExplorer"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(960, (parent?.width ?? 960) - 24)
    height: Math.min(564, (parent?.height ?? 564) - 24)
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    onOpened: {
        search.forceActiveFocus();
        search.selectAll();
    }
    onClosed: {
        pointedShape = "";
        sequence.stop();
        delay.stop();
        positions.close();
    }

    ChordInput { id: input }
    ChordExplorerModel {
        id: finder
        onStateChanged: {
            root.originalShape = "";
            root.useOriginal = false;
            sequence.stop();
            search.text = query;
            delay.restart();
            root.notice = "";
        }
    }
    ChordLibraryModel {
        id: library
        remember: root.remember
        favouritesOnly: true
    }
    ChordPositionsModel {
        id: positions
        objectName: "chordPositions"
        document: root.editor.document
        pageSize: 6
        onSelectionChanged: sequence.stop()
    }
    Timer {
        id: delay
        interval: 160
        onTriggered: {
            positions.chordSymbol = root.symbol;
            positions.open();
        }
    }

    Timer {
        id: sequence
        property var pitches: []
        property int step: 0
        repeat: true
        triggeredOnStart: true
        interval: 180
        onTriggered: {
            if (step < pitches.length)
                root.sound.auditionMidi(pitches[step++]);
            if (step >= pitches.length)
                stop();
        }
    }

    component Caption: PlainLabel {
        color: Theme.inkSoft
        font.pixelSize: Theme.fontBody
    }

    contentItem: ColumnLayout {
        spacing: 12
        RowLayout {
            PlainLabel {
                text: qsTr("Chord explorer")
                font.pixelSize: Theme.fontTitle
                font.bold: true
                color: Theme.ink
            }
            Caption {
                Layout.leftMargin: 12
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: root.contextInfo.tuning ? root.contextInfo.tuning + "   ·   " + qsTr("Capo %1").arg(root.contextInfo.capo) : ""
            }
            IconButton {
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
        Flickable {
            id: pane
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: Math.max(width, 720)
            contentHeight: Math.max(height, 388)
            ScrollBar.vertical: ScrollBar {}
            ScrollBar.horizontal: ScrollBar {}
            FocusFollower {
                view: pane
            }

            RowLayout {
                width: pane.contentWidth
                height: pane.contentHeight
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 450
                    Layout.fillHeight: true
                    spacing: 12
                    RowLayout {
                        Repeater {
                            model: [qsTr("Name"), qsTr("Fretboard"), qsTr("Keyboard"), qsTr("Favourites")]
                            delegate: Chip {
                                required property int index
                                required property string modelData
                                text: modelData
                                on: root.mode === index
                                enabled: index !== 1 || root.contextInfo.strings > 0
                                onClicked: {
                                    root.mode = index;
                                    if (index === 1 || index === 2)
                                        root.identify();
                                    if (index === 0)
                                        search.forceActiveFocus();
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: root.mode === 0
                        Layout.fillWidth: true
                        spacing: 10
                        Field {
                            id: search
                            objectName: "chordQuery"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(264)
                            Accessible.name: qsTr("Chord name")
                            placeholderText: qsTr("Try Cmaj7, Dm9 or G/B")
                            onTextEdited: root.choose(text)
                            onAccepted: if (!finder.resolved && finder.suggestions.length) root.choose(finder.suggestions[0].symbol)
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 4
                            Repeater {
                                model: finder.suggestions.slice(0, 4)
                                delegate: Chip {
                                    required property var modelData
                                    text: modelData.symbol
                                    onClicked: root.choose(text)
                                }
                            }
                        }
                        Caption { text: qsTr("Root, quality and seventh") }
                        RowLayout {
                            PopupComboBox {
                                Layout.preferredWidth: Theme.scaled(56)
                                Accessible.name: qsTr("Root")
                                model: ["C", "D", "E", "F", "G", "A", "B"]
                                currentIndex: finder.rootStep
                                onActivated: index => finder.setBuilderRoot(index, finder.rootAlter)
                            }
                            PopupComboBox {
                                Layout.preferredWidth: Theme.scaled(54)
                                Accessible.name: qsTr("Accidental")
                                model: ["♭", "♮", "♯"]
                                currentIndex: finder.rootAlter + 1
                                onActivated: index => finder.setBuilderRoot(finder.rootStep, index - 1)
                            }
                            PopupComboBox {
                                popupWidthLimit: Theme.scaled(108)
                                Accessible.name: qsTr("Quality")
                                model: [qsTr("Major"), qsTr("Minor"), "dim", "aug", "sus2", "sus4", "5"]
                                currentIndex: finder.quality
                                onActivated: index => finder.setBuilderQuality(index)
                            }
                            PopupComboBox {
                                Layout.preferredWidth: Theme.scaled(76)
                                Accessible.name: qsTr("Seventh")
                                model: ["—", "7", "maj7", "dim7"]
                                currentIndex: finder.seventh
                                onActivated: index => finder.setBuilderSeventh(index)
                            }
                        }
                        RowLayout {
                            Caption { text: qsTr("Extensions") }
                            Repeater {
                                model: [6, 9, 11, 13]
                                delegate: Chip {
                                    required property int modelData
                                    text: modelData
                                    on: modelData === 6 ? finder.hasSixth : finder.extensions.includes(modelData)
                                    onClicked: modelData === 6 ? finder.setBuilderHasSixth(!on) : finder.toggleExtension(modelData)
                                }
                            }
                        }
                        Caption { text: qsTr("Notes at the cursor") }
                        Caption {
                            visible: !root.contextInfo.atBeat?.length
                            text: qsTr("No chord identified at this beat.")
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 4
                            Repeater {
                                model: root.contextInfo.atBeat ?? []
                                delegate: Chip {
                                    required property var modelData
                                    text: (modelData.exact ? "" : "≈ ") + modelData.name
                                    onClicked: root.choose(modelData.name)
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: root.mode === 1
                        Layout.fillWidth: true
                        Field {
                            id: shapeEntry
                            objectName: "chordFrets"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(266)
                            placeholderText: qsTr("Low to high, e.g. x32010")
                            Accessible.name: placeholderText
                            onTextEdited: {
                                const parsed = input.parse(text);
                                root.frets = parsed.length ? parsed : Array(root.contextInfo.strings).fill(-1);
                                root.identify();
                            }
                        }
                        ChordBoard {
                            id: board
                            Layout.fillWidth: true
                            frets: root.frets
                            limit: root.contextInfo.frets ?? 0
                            onEdited: values => root.setFrets(values)
                        }
                    }
                    ColumnLayout {
                        visible: root.mode === 2
                        Layout.fillWidth: true
                        spacing: 16
                        RowLayout {
                            TextButton {
                                text: "−"
                                Accessible.name: qsTr("Octave down")
                                enabled: keysView.base > 0
                                onClicked: keysView.base -= 12
                            }
                            Caption { text: qsTr("Octave %1").arg(keysView.base / 12 - 1) }
                            TextButton {
                                text: "+"
                                Accessible.name: qsTr("Octave up")
                                enabled: keysView.base < 96
                                onClicked: keysView.base += 12
                            }
                            Item { Layout.fillWidth: true }
                            TextButton {
                                text: qsTr("Clear")
                                onClicked: {
                                    root.keys = [];
                                    root.identify();
                                }
                            }
                        }
                        ChordKeys {
                            id: keysView
                            Layout.fillWidth: true
                            notes: root.keys
                            onPicked: midi => {
                                root.keys = notes.includes(midi) ? notes.filter(n => n !== midi) : notes.concat([midi]);
                                root.identify();
                            }
                        }
                    }
                    Caption {
                        visible: root.mode === 1 || root.mode === 2
                        text: root.matches.length ? qsTr("Possible chords · ≈ approximate") : qsTr("Select notes to identify a chord.")
                    }
                    Flow {
                        visible: root.mode === 1 || root.mode === 2
                        Layout.fillWidth: true
                        spacing: 4
                        Repeater {
                            model: root.matches
                            delegate: Chip {
                                required property var modelData
                                text: (modelData.exact ? "" : "≈ ") + modelData.name
                                on: root.symbol === modelData.name
                                onClicked: root.chooseMatch(modelData)
                            }
                        }
                    }
                    ListView {
                        id: saved

                        visible: root.mode === 3
                        Layout.fillHeight: true
                        Layout.fillWidth: true
                        clip: true
                        spacing: 6
                        model: library.favourites
                        FocusFollower {
                            view: saved
                        }
                        Caption {
                            visible: !library.favourites.length
                            text: qsTr("Save a position to find it here.")
                        }
                        delegate: RowLayout {
                            required property var modelData
                            width: ListView.view.width
                            TextButton {
                                Layout.fillWidth: true
                                text: parent.modelData.name
                                onClicked: {
                                    const entry = parent.modelData;
                                    const same = entry.tuning === root.contextInfo.tuning && entry.capo === root.contextInfo.capo;
                                    root.choose(entry.chordSymbol, same ? entry.shape : "");
                                    if (!same)
                                        root.notice = qsTr("Different tuning or capo. Showing new positions.");
                                }
                            }
                            TextButton {
                                text: qsTr("Remove")
                                onClicked: library.toggleFavourite(parent.modelData.id)
                            }
                        }
                    }
                    Item { Layout.fillHeight: true; visible: root.mode !== 3 }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 390
                    Layout.fillHeight: true
                    color: Theme.bar
                    radius: Theme.radiusCard
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 8
                        RowLayout {
                            PlainLabel {
                                Layout.rightMargin: 10
                                text: root.symbol || "—"
                                font.pixelSize: Theme.fontTitle * 1.6
                                font.bold: true
                                color: Theme.accentInk
                            }
                            Caption {
                                Layout.fillWidth: true
                                text: root.symbol ? finder.tones.map(t => t.pitch).join("  ·  ") : ""
                                elide: Text.ElideRight
                            }
                            TextButton {
                                text: qsTr("Listen")
                                enabled: (root.ready || root.useOriginal) && root.sound !== null && !root.sound.playingSong
                                onClicked: {
                                    sequence.stop();
                                    sequence.step = 0;
                                    sequence.pitches = root.useOriginal ? input.soundingKeys(root.originalShape)
                                                                       : positions.preview.auditionMidi;
                                    sequence.start();
                                }
                            }
                        }
                        StringPreview {
                            objectName: "chordDiagramPreview"
                            Layout.fillWidth: true
                            Layout.maximumWidth: Theme.scaled(224)
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredHeight: Theme.scaled(76)
                            visible: root.contextInfo.strings > 0
                            notes: root.contextInfo.tuning ?? ""
                            frets: root.visible && (root.pointedShape || root.shape)
                                   ? input.parse(root.pointedShape || root.shape) : []
                        }
                        RowLayout {
                            Caption {
                                Layout.fillWidth: true
                                text: qsTr("Positions")
                            }
                            PopupComboBox {
                                visible: root.contextInfo.strings > 0
                                Accessible.name: qsTr("Difficulty")
                                model: [qsTr("Beginner"), qsTr("Intermediate"), qsTr("Advanced")]
                                currentIndex: positions.difficultyPreset - 1
                                onActivated: index => positions.setFilterPreset(index)
                            }
                        }
                        Chip {
                            visible: root.originalShape.length > 0
                            text: qsTr("Original · %1").arg(root.originalShape)
                            on: root.useOriginal
                            onClicked: root.useOriginal = true
                        }
                        ListView {
                            id: cards
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 4
                            model: positions
                            currentIndex: positions.selectedIndex
                            keyNavigationEnabled: false
                            Keys.onUpPressed: positions.selectPrevious()
                            Keys.onDownPressed: positions.selectNext()
                            ScrollBar.vertical: Scroll {}
                            FocusFollower {
                                view: cards
                            }
                            Caption {
                                anchors.centerIn: parent
                                visible: !root.ready
                                text: !root.symbol ? qsTr("Choose a chord") : delay.running || positions.searching
                                      ? qsTr("Searching…") : qsTr("No positions for this filter")
                            }
                            delegate: Chip {
                                required property int index
                                required property string shapeText
                                required property var soundingNotes
                                width: ListView.view.width - 10
                                visible: root.ready
                                implicitHeight: 34
                                text: shapeText + (root.contextInfo.strings ? "     ·     " + soundingNotes.join(" ") : "")
                                onHoveredChanged: {
                                    if (hovered)
                                        root.pointedShape = shapeText;
                                    else if (root.pointedShape === shapeText)
                                        root.pointedShape = "";
                                }
                                on: !root.useOriginal && positions.selectedIndex === index
                                onClicked: {
                                    root.useOriginal = false;
                                    positions.selectIndex(index);
                                }
                            }
                        }
                        RowLayout {
                            TextButton {
                                text: "‹"
                                Accessible.name: qsTr("Previous positions")
                                enabled: root.ready && positions.hasPrevious
                                onClicked: positions.previousPage()
                            }
                            Caption {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: root.ready ? qsTr("%1–%2 of %3").arg(positions.pageOffset + 1)
                                                   .arg(positions.pageOffset + positions.count).arg(positions.totalRetained) : ""
                            }
                            TextButton {
                                text: "›"
                                Accessible.name: qsTr("More positions")
                                enabled: root.ready && positions.hasMore
                                onClicked: positions.nextPage()
                            }
                        }
                    }
                }
            }
        }
        Caption {
            visible: root.notice.length > 0
            text: root.notice
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        RowLayout {
            TextButton {
                text: qsTr("Save favourite")
                enabled: root.symbol.length > 0 && (root.shape.length > 0 || !root.contextInfo.strings)
                onClicked: {
                    const name = root.symbol + (root.shape ? " · " + root.shape : "");
                    const saved = library.saveFavourite(name, root.symbol, root.shape,
                                                        root.contextInfo.tuning, root.contextInfo.capo);
                    root.notice = saved.ok ? qsTr("Saved to favourites.") : qsTr("Could not save this favourite.");
                }
            }
            Item { Layout.fillWidth: true }
            TextButton {
                objectName: "insertDiagram"
                visible: root.contextInfo.strings > 0
                enabled: root.symbol.length > 0 && root.shape.length > 0
                text: root.editor.caretChord ? qsTr("Replace with diagram") : qsTr("Insert with diagram")
                onClicked: root.insert(true)
            }
            TextButton {
                objectName: "insertSymbol"
                enabled: root.symbol.length > 0
                kind: "main"
                text: root.editor.caretChord ? qsTr("Replace symbol") : qsTr("Insert symbol")
                onClicked: root.insert(false)
            }
        }
    }
}
