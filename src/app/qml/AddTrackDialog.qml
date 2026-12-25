// SPDX-License-Identifier: AGPL-3.0-or-later
// The Add track window (ADR-0485). An instrument is picked from its family or
// by any of its names; what it lacks is not asked. The track is seen as the
// score will show it, and heard, before it is added, and one can follow another
// without leaving.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document
    property AudioController playback: null
    property alias remember: choices.remember
    property alias settingsFile: choices.settingsFile
    readonly property alias instrumentChoices: choices
    readonly property alias track: trackDraft

    /// A track was added, at that place.
    signal added(int track)
    signal soundFontRequested

    /// The family shown while nothing is searched for.
    property string family: "usual"
    /// What is shown, and which of it is chosen.
    property var rows: []
    property int current: -1
    readonly property var chosen: rows[current] ?? null
    readonly property string selectedPresetId: chosen?.id ?? ""
    readonly property bool searching: search.text.trim().length > 0
    /// How many tracks were added since it opened.
    property int addedHere: 0
    /// Hears each instrument as it is chosen.
    property bool hears: false
    // Fading out: a second click or Enter adds nothing more.
    property bool leaving: false

    // A window without much room: everything is a little smaller.
    readonly property bool low: (parent?.height ?? 900) < Theme.scaled(700)
    readonly property bool narrow: (parent?.width ?? 1400) < Theme.scaled(900)

    function keyOf(row): string {
        return row ? row.id + "|" + row.tuning : "";
    }

    /// Reads what is to be shown again; the chosen one stays so when it is
    /// still there and `keeps`.
    function refresh(keeps: bool) {
        const key = keyOf(chosen);
        // Read from the field: `searching` may not have followed it yet.
        const words = search.text.trim();
        rows = words.length > 0 ? choices.search(words) : choices.entries(family);
        const at = keeps ? rows.findIndex(row => keyOf(row) === key) : -1;
        if (at >= 0) {
            current = at;
            return;
        }
        current = -1;
        grid.showFirst();
        if (rows.length > 0)
            choose(0);
    }

    function choose(index: int) {
        if (index < 0 || index >= rows.length)
            return;
        const same = index === current;
        current = index;
        if (same)
            return;
        setup.closeSheets();
        stop();
        trackDraft.choose(rows[index].id, rows[index].tuning);
        if (hears)
            play();
    }

    function move(across: int, down: int) {
        const to = grid.beside(across, down);
        choose(to);
        grid.show(to);
    }

    function selectFamily(id: string) {
        family = id;
        if (search.text.length > 0)
            search.clear(); // which reads the rows again
        else
            refresh(false);
    }

    function play() {
        if (playback && trackDraft.ready && rows.length > 0)
            playback.auditionTrack(trackDraft);
    }
    function stop() {
        playback?.stopInstrumentAudition();
    }
    function togglePlay() {
        if (playback?.instrumentAuditioning)
            stop();
        else
            play();
    }
    // What is heard follows what changes.
    function playAgain() {
        if (hears || playback?.instrumentAuditioning)
            play();
    }

    /// Adds the track; `more` keeps the window open for another one.
    function add(more: bool) {
        // Asked for with a key, a number being typed is still in its field.
        if (search.Window.activeFocusItem?.holdsNumber === true)
            search.forceActiveFocus();
        if (leaving || rows.length === 0 || !trackDraft.ready)
            return;
        setup.closeSheets();
        stop();
        const at = trackDraft.add();
        if (at < 0)
            return;
        ++addedHere;
        if (chosen.family !== "midi")
            choices.recordRecent(chosen.id);
        added(at);
        if (more) {
            // The same instrument, as it comes, for the next.
            trackDraft.choose(chosen.id, chosen.tuning);
            search.selectWhole();
        } else {
            accept();
        }
    }

    objectName: "addTrackDialog"
    title: qsTr("Add track")
    focus: true
    width: Math.min(Theme.scaled(920), (parent?.width ?? 968) - (narrow ? 24 : 48))
    height: Math.min(implicitHeight, (parent?.height ?? 900) - (low ? 24 : 48))
    padding: low ? 16 : 20
    topPadding: low ? 12 : 18
    bottomPadding: low ? 14 : 20
    // The title shares its line with the search, and the buttons theirs with
    // the song.
    header: null
    footer: null

    onAboutToShow: {
        leaving = false;
        addedHere = 0;
        family = "usual";
        trackDraft.forget();
        search.clear();
        refresh(false);
    }
    onOpened: search.forceActiveFocus()
    onAboutToHide: {
        leaving = true;
        setup.closeSheets();
        stop();
    }

    InstrumentChoices {
        id: choices
    }
    TrackDraft {
        id: trackDraft
        document: root.document
    }

    Shortcut {
        sequences: [StandardKey.Find]
        enabled: root.opened
        onActivated: search.selectWhole()
    }
    Shortcut {
        sequences: ["Ctrl+Return", "Ctrl+Enter"]
        enabled: root.opened
        onActivated: root.add(true)
    }

    contentItem: ColumnLayout {
        spacing: Theme.scaled(root.low ? 9 : 12)

        RowLayout {
            spacing: Theme.scaled(20)

            PlainLabel {
                text: root.title
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            Item {
                Layout.fillWidth: true
                implicitHeight: search.implicitHeight

                Field {
                    id: search

                    anchors.fill: parent
                    objectName: "addTrackSearch"
                    implicitHeight: Theme.scaled(root.low ? 30 : 34)
                    leftPadding: Theme.scaled(36)
                    rightPadding: Theme.scaled(36)
                    placeholderText: qsTr("Search: rhodes, drop d, 5 string bass, sitar…")
                    Accessible.name: qsTr("Search instruments")
                    onTextChanged: {
                        if (root.visible) {
                            root.stop();
                            root.refresh(false);
                        }
                    }
                    onAccepted: root.add(false)
                    Keys.onPressed: event => {
                        const empty = length === 0;
                        if (event.key === Qt.Key_Down) {
                            root.move(0, 1);
                        } else if (event.key === Qt.Key_Up) {
                            root.move(0, -1);
                        } else if (event.key === Qt.Key_Right && empty) {
                            root.move(1, 0);
                        } else if (event.key === Qt.Key_Left && empty) {
                            root.move(-1, 0);
                        } else if (event.key === Qt.Key_Space && empty) {
                            root.togglePlay();
                        } else if (event.key === Qt.Key_Escape && !empty) {
                            clear();
                        } else {
                            return;
                        }
                        event.accepted = true;
                    }
                }
                Icon {
                    x: Theme.scaled(10)
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.scaled(18)
                    height: width
                    path: Icons.search
                    color: Theme.inkSoft
                }
                IconButton {
                    anchors.right: parent.right
                    anchors.rightMargin: 3
                    anchors.verticalCenter: parent.verticalCenter
                    objectName: "addTrackSearchClear"
                    visible: search.length > 0
                    implicitWidth: Theme.toolSmall
                    implicitHeight: Theme.toolSmall
                    iconPath: Icons.close
                    tip: qsTr("Clear the search")
                    onClicked: {
                        search.clear();
                        search.forceActiveFocus();
                    }
                }
            }
        }

        AddTrackFamilies {
            Layout.fillWidth: true
            families: choices.families
            current: root.searching ? root.chosen?.family ?? "" : root.family
            found: root.searching ? root.rows.map(row => row.family) : null
            tileHeight: Theme.scaled(root.narrow ? 38 : root.low ? 44 : 62)
            iconSize: Theme.scaled(root.narrow ? 17 : root.low ? 19 : 26)
            letters: root.low || root.narrow ? Theme.fontCaption : Theme.fontSmall
            onChosen: family => root.selectFamily(family)
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: Theme.scaled(76)
            Layout.preferredHeight: Theme.scaled(root.low ? 154 : 184)
            Layout.maximumHeight: Theme.scaled(root.low ? 154 : 184)

            AddTrackGrid {
                id: grid

                anchors.fill: parent
                rows: root.rows
                current: root.current
                draft: trackDraft
                favourites: choices.favouriteIds
                headed: !root.searching && root.family === "midi"
                large: !root.searching && !root.narrow && root.rows.length <= 8
                columns: root.narrow ? 3 : 4
                cell: Theme.scaled(root.low ? 34 : 40)
                gap: Theme.scaled(root.low ? 4 : 6)
                tileSize: Theme.scaled(root.low ? 26 : 30)
                onChosen: index => root.choose(index)
                onTaken: index => {
                    root.choose(index);
                    root.add(false);
                }
                onStarred: id => {
                    choices.toggleFavourite(id);
                    if (!root.searching && root.family === "usual")
                        root.refresh(true);
                }
            }
            Column {
                anchors.centerIn: parent
                width: parent.width
                visible: root.rows.length === 0
                spacing: 4

                PlainLabel {
                    width: parent.width
                    objectName: "addTrackNothing"
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Nothing is called “%1”").arg(search.text.trim())
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }
                PlainLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Try the name, the family or the tuning, in English or Spanish.")
                    font.pixelSize: Theme.fontBody
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            // As high for every instrument: the window does not jump.
            Layout.minimumHeight: Theme.scaled(root.low ? 174 : 182) + setup.noticeHeight
            spacing: Theme.scaled(root.narrow ? 14 : 22)

            AddTrackSetup {
                id: setup

                Layout.fillWidth: false
                // Of the window's width: the layout's own would be asked while it is set.
                Layout.preferredWidth: (root.availableWidth - parent.spacing) * 43 / 93
                Layout.alignment: Qt.AlignTop
                draft: trackDraft
                document: root.document
                playback: root.playback
                hears: root.hears
                tight: root.narrow
                rowSpacing: Theme.scaled(root.low ? 6 : 8)
                onAccepted: root.add(false)
                onRetuned: root.playAgain()
                onSoundTried: root.play()
                onPlayToggled: root.togglePlay()
                onHearsToggled: {
                    root.hears = !root.hears;
                    if (root.hears)
                        root.play();
                }
                onSoundFontRequested: root.soundFontRequested()
            }
            AddTrackSample {
                Layout.fillWidth: true
                Layout.fillHeight: true
                draft: trackDraft
                heard: root.playback?.instrumentSounding ?? false
                abbreviated: setup.abbreviating
                onTurned: root.playAgain()
            }
        }

        RowLayout {
            spacing: 8

            AddTrackStrip {
                Layout.fillWidth: true
                document: root.document
                draft: trackDraft
                added: root.addedHere
                counted: !root.narrow
                onRemoved: track => {
                    --root.addedHere;
                    root.document.removeTrack(track);
                }
            }
            TextButton {
                objectName: "addTrackCancel"
                text: root.addedHere > 0 ? qsTr("Done") : qsTr("Cancel")
                onClicked: root.reject()
                Keys.onReturnPressed: click()
                Keys.onEnterPressed: click()
            }
            TextButton {
                objectName: "addTrackAddMore"
                enabled: root.rows.length > 0
                text: qsTr("Add and go on")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("Adds the track and leaves the window open for the next one (Ctrl+Enter)")
                onClicked: root.add(true)
                Keys.onReturnPressed: click()
                Keys.onEnterPressed: click()
            }
            TextButton {
                objectName: "addTrackAccept"
                kind: "main"
                enabled: root.rows.length > 0
                text: qsTr("Add track")
                onClicked: root.add(false)
                Keys.onReturnPressed: click()
                Keys.onEnterPressed: click()
            }
        }
    }
}
