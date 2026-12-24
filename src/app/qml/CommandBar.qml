// SPDX-License-Identifier: AGPL-3.0-or-later
// Menus, entry mode and command search above a centred transport. The song
// string uses the space below the controls for section names and measure ticks.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    required property ScoreDocument document
    required property AudioController playback
    /// Whether a score is open.
    property bool hasScore: false
    /// Whether something typed in a field is not in the song yet.
    property bool typed: false
    readonly property bool unsaved: document.modified || typed
    property bool remember: false
    property real timelineHeight: Theme.fontCaption + 17
    /// The menus: an AppMenuBar, in the upper row.
    property alias menus: menuSlot.data
    // Keep the entry mode after the menus in the upper row for Tab.
    property alias topRow: entryHost

    signal openRequested
    signal saveRequested
    signal addTrackRequested
    /// Whether the command palette shows: its button is lit.
    property bool commandsShown: false

    /// The command palette's button (ADR-0135).
    signal commandsRequested

    /// Whether Settings shows: its gear is lit; and the gear was pressed.
    property bool settingsShown: false
    signal settingsRequested

    function toggleTempoMap() {
        if (!root.hasScore)
            return;
        if (tempoMapLoader.item && tempoMapLoader.item.opened) {
            tempoMapLoader.item.close();
            return;
        }
        tempoMapLoader.active = true;
        const popover = tempoMapLoader.item;
        if (!popover)
            return;
        popover.open();
    }

    onHasScoreChanged: {
        if (!hasScore && tempoMapLoader.item && tempoMapLoader.item.opened)
            tempoMapLoader.item.close();
    }

    /// The measure playback stands in, from 1; the caret's before the song
    /// has a sequence to play.
    readonly property int playingMeasure: {
        const revision = sequenceRevision;
        const played = hasScore ? document.measureAt(playback.position) : -1;
        return played >= 0 ? played + 1 : Math.max(1, document.caretMeasure + 1);
    }
    TempoClock { id: meter }
    property int sequenceRevision: 0
    Connections {
        target: root.document
        function onSequenceChanged() { ++root.sequenceRevision; }
    }
    readonly property real writtenTempo: {
        const revision = sequenceRevision;
        return meter.writtenBpm(hasScore ? document : null, playback.position);
    }
    readonly property real playingTempo: Math.round(writtenTempo * document.speed / 10) / 10
    function bpm(value: real): string {
        const rounded = Math.round(value * 10) / 10;
        return rounded.toLocaleString(Qt.locale(), "f", Number.isInteger(rounded) ? 0 : 1);
    }

    /// "m:ss" for a number of seconds.
    function clock(seconds: real): string {
        const whole = Math.max(0, Math.floor(seconds));
        const rest = whole % 60;
        return Math.floor(whole / 60) + ":" + (rest < 10 ? "0" : "") + rest;
    }

    component BarTool: IconButton {
        implicitWidth: 30
        implicitHeight: Theme.toolSmall
        padding: 4
        nightBar: true
    }

    /// The two rows: the menus, then everything else.
    readonly property real menuRowHeight: Math.max(32, Theme.control + 4)
    readonly property real mainRowHeight: Math.max(56, well.height + 10)
    /// The room at the left and the right edge of the lower row.
    readonly property real edgeLeft: 10
    readonly property real edgeRight: 8
    readonly property string commandKeys: KeyMap.labels["help.findCommand"] ?? ""
    readonly property real wellEdge: 2
    /// Between the file tools and the transport, and between the readings and
    /// the practice controls; the transport and its readings.
    readonly property real zoneGap: 12
    readonly property real readingsGap: 12
    /// Between the practice controls and the command palette's button.
    readonly property real rightGap: 8
    // The palette's button: an icon in a narrow window, then a field with its
    // name and its keys, which grows to read as a field when there is room.
    readonly property real compactSearchWidth: 30
    /// The gear of Settings, at the right of it, and the room between them.
    readonly property real gearWidth: 30 + panels.spacing
    readonly property real wideSearchWidth: Math.ceil(10 + 16 + 8 + searchLabelMetrics.advanceWidth
                                                      + (commandKeys.length > 0
                                                         ? 12 + searchKeyMetrics.advanceWidth + 10
                                                         : 0) + 6)
    readonly property real roomySearchWidth: Math.max(wideSearchWidth, 200)
    /// Room kept over what the parts measure, so that a font a little wider
    /// than the one measured (Linux's) still leaves them inside the bar.
    readonly property real fontSlack: 12

    // At narrow widths keep the current position, leaving totals in the tips.
    // The two wings can expand independently without moving the centre.
    readonly property bool compact: hasScore && width < 900
    readonly property real centreWidth: hasScore ? transport.implicitWidth + readingsGap + well.width : 0
    readonly property real wingWidth: hasScore ? (width - centreWidth) / 2 - zoneGap : width / 2
    readonly property real entryWidth: entryHost.children.length && hasScore
                                       ? entryHost.children[0].implicitWidth + 10 : 0
    readonly property real searchSpace: width - menuSlot.x - menuSlot.width - entryWidth
                                        - gearWidth - edgeRight - fontSlack
    readonly property bool searchAbove: searchSpace >= compactSearchWidth
    readonly property bool showSearchLabel: searchSpace >= wideSearchWidth
    readonly property bool roomySearch: searchSpace >= roomySearchWidth
    readonly property real searchReserve: searchAbove ? 0 : compactSearchWidth + gearWidth + rightGap
    // Keep the ruler stable when the first section is named or removed.
    implicitHeight: menuRowHeight + mainRowHeight + (hasScore ? timelineHeight : 0)
    color: Theme.night

    TextMetrics {
        id: searchLabelMetrics

        font.pixelSize: Theme.fontSmall
        text: qsTr("Find a command")
    }

    TextMetrics {
        id: searchKeyMetrics

        font.pixelSize: Theme.fontCaption
        text: root.commandKeys
    }

    // The upper row.
    Item {
        id: menuRow

        width: parent.width
        height: root.menuRowHeight

        Item {
            id: menuSlot

            objectName: "menus"
            x: root.edgeLeft - 8
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: children.length > 0 ? children[0].implicitWidth : 0
            implicitHeight: children.length > 0 ? children[0].implicitHeight : 0
            width: implicitWidth
            height: implicitHeight
        }
    }

    Item {
        id: entryHost

        width: root.width - (root.searchAbove ? panels.width + root.edgeRight : 0)
        height: root.menuRowHeight
    }

    Row {
        id: panels

        objectName: "panelTools"
        spacing: 4
        x: root.width - width - root.edgeRight
        y: root.searchAbove ? (root.menuRowHeight - height) / 2
                            : mainRow.y + (mainRow.height - height) / 2

        AbstractButton {
            id: commandsButton
            HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

            // Whether the palette showed as the button was pressed: the
            // press outside it closed it, and the click must not open it
            // again.
            property bool wasShown: false

            objectName: "commandsButton"
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: root.roomySearch ? root.roomySearchWidth
                                            : root.showSearchLabel ? root.wideSearchWidth
                                                                   : root.compactSearchWidth
            implicitHeight: root.showSearchLabel ? Theme.control : Theme.toolSmall
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.name: qsTr("Find a command")
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: KeyMap.tip(qsTr("Find a command"), root.commandKeys)
            onPressed: wasShown = root.commandsShown
            onClicked: {
                if (!wasShown)
                    root.commandsRequested();
                wasShown = false;
            }

            contentItem: Item {
                Icon {
                    id: searchIcon

                    x: root.showSearchLabel ? 10 : (parent.width - width) / 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    height: 16
                    path: Icons.search
                    // Lit while the palette shows, as the panels' buttons are.
                    color: root.commandsShown ? Theme.lilac
                                              : commandsButton.hovered ? Theme.pearl
                                                                       : Theme.pearlSoft
                }
                PlainLabel {
                    x: searchIcon.x + searchIcon.width + 8
                    width: Math.max(0, (keyCap.visible ? keyCap.x - 12 : parent.width - 6) - x)
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.showSearchLabel
                    tells: false
                    text: qsTr("Find a command")
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontSmall
                    color: commandsButton.hovered || root.commandsShown ? Theme.pearl
                                                                        : Theme.pearlSoft
                }
                KeyCap {
                    id: keyCap

                    x: parent.width - width - 6
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.showSearchLabel && root.commandKeys.length > 0
                    night: true
                    keys: root.commandKeys
                }
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: commandsButton.down || root.commandsShown
                       ? Theme.nightPressed
                       : commandsButton.hovered ? Theme.nightHover
                                                : root.showSearchLabel ? Theme.nightWell
                                                                       : "transparent"
                border.width: commandsButton.visualFocus ? 2 : root.showSearchLabel ? 1 : 0
                border.color: commandsButton.visualFocus ? Theme.lilac : Theme.nightLine
            }
        }

        BarTool {
            objectName: "settingsButton"
            anchors.verticalCenter: parent.verticalCenter
            iconPath: Icons.gear
            tip: qsTr("Settings")
            keys: KeyMap.labels["edit.preferences"] ?? ""
            checked: root.settingsShown
            onClicked: root.settingsRequested()
        }
    }

    Rectangle {
        width: parent.width
        height: 1
        y: root.menuRowHeight
        color: Theme.nightLine
    }

    // The lower row. Its parts are in the order Tab goes through them.
    Item {
        id: mainRow

        y: root.menuRowHeight
        width: parent.width
        height: root.mainRowHeight

        RowLayout {
            id: leftGroup

            x: root.edgeLeft
            height: parent.height
            spacing: 10

            Column {
                id: song

                readonly property real room: root.wingWidth - root.edgeLeft - files.implicitWidth - 24
                visible: root.hasScore && room >= 88
                Layout.preferredWidth: Math.min(180, Math.max(0, room))
                spacing: 1

                PlainLabel {
                    width: parent.width
                    text: root.document.title
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.pearl
                }
                PlainLabel {
                    width: parent.width
                    text: root.unsaved ? qsTr("Unsaved changes")
                                       : root.document.savesInPlace ? qsTr("Saved")
                                                                    : qsTr("Not saved")
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontCaption
                    color: root.unsaved ? Theme.lilac : Theme.pearlSoft
                }
            }

            Rectangle {
                visible: song.visible
                implicitWidth: 1
                implicitHeight: Theme.toolSmall
                color: Theme.nightLine
            }

            Item {
                objectName: "fileTools"
                implicitWidth: files.implicitWidth + 2
                implicitHeight: Theme.control

                Row {
                    id: files

                    anchors.centerIn: parent
                    spacing: 2

                    BarTool {
                        iconPath: Icons.open
                        tip: qsTr("Open a score")
                        keys: KeyMap.labels["file.open"] ?? ""
                        onClicked: root.openRequested()
                    }
                    BarTool {
                        visible: root.hasScore
                        enabled: root.unsaved || !root.document.savesInPlace
                        iconPath: Icons.save
                        tip: qsTr("Save")
                        keys: KeyMap.labels["file.save"] ?? ""
                        onClicked: root.saveRequested()
                    }
                    BarTool {
                        visible: root.hasScore
                        enabled: root.document.canUndo
                        iconPath: Icons.undo
                        tip: root.document.canUndo ? qsTr("Undo %1").arg(root.document.undoName)
                                                   : qsTr("Undo")
                        keys: KeyMap.labels["edit.undo"] ?? ""
                        onClicked: root.document.undo()
                    }
                    BarTool {
                        visible: root.hasScore
                        enabled: root.document.canRedo
                        iconPath: Icons.redo
                        tip: root.document.canRedo ? qsTr("Redo %1").arg(root.document.redoName)
                                                   : qsTr("Redo")
                        keys: KeyMap.labels["edit.redo"] ?? ""
                        onClicked: root.document.redo()
                    }
                    BarTool {
                        objectName: "addTrackTool"
                        visible: root.hasScore
                        iconPath: Icons.addTrack
                        tip: qsTr("Add track")
                        keys: KeyMap.labels["edit.addTrack"] ?? ""
                        onClicked: root.addTrackRequested()
                    }
                }
            }
        }

        // The transport: to the start and play, in the middle of the window
        // when the parts at its sides leave room for it, else as near as they
        // do; the readings follow it.
        Row {
            id: transport

            objectName: "transport"
            anchors.verticalCenter: parent.verticalCenter
            visible: root.hasScore
            x: {
                const low = root.edgeLeft + leftGroup.implicitWidth + root.zoneGap;
                const high = mainRow.width - root.edgeRight - root.searchReserve - rightGroup.implicitWidth - root.zoneGap
                             - (well.visible ? root.readingsGap + well.width : 0) - width;
                return Math.max(low, Math.min((mainRow.width - root.centreWidth) / 2, high));
            }
            spacing: 4

            BarTool {
                anchors.verticalCenter: parent.verticalCenter
                iconPath: Icons.toStart
                tip: qsTr("Back to the start")
                keys: KeyMap.labels["sound.stop"] ?? ""
                enabled: root.playback.playingSong || root.playback.position > 0
                onClicked: root.playback.stopPlayback()
            }

            // The one filled control of the window, and the one round one.
            AbstractButton {
                id: playButton
                HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

                objectName: "playButton"
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 40
                implicitHeight: 40
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.name: root.playback.playingSong ? qsTr("Pause") : qsTr("Play")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: KeyMap.tip(root.playback.playingSong ? qsTr("Pause") : qsTr("Play"),
                                         KeyMap.labels["sound.play"] ?? "")
                onClicked: root.playback.togglePlayback()

                background: Rectangle {
                    radius: width / 2
                    color: playButton.down ? Qt.darker(Theme.accent, 1.18)
                                           : playButton.hovered ? Qt.lighter(Theme.accent, 1.14)
                                                                : Theme.accent
                    border.width: playButton.visualFocus ? 2 : 0
                    border.color: Theme.pearl
                }

                contentItem: Item {
                    Icon {
                        anchors.centerIn: parent
                        // The triangle looks centred a little to the right.
                        anchors.horizontalCenterOffset: root.playback.playingSong ? 0 : 1
                        color: Theme.accentText
                        filled: true
                        lineWidth: 1.4
                        path: root.playback.playingSong ? Icons.pause : Icons.play
                    }
                }
            }
        }

        // The readings, each in its cell, in one pill beside the transport.
        Rectangle {
            id: well

            objectName: "readings"
            anchors.verticalCenter: parent.verticalCenter
            x: transport.x + transport.width + root.readingsGap
            visible: root.hasScore
            width: cells.implicitWidth + root.wellEdge
            height: cells.implicitHeight + 4
            radius: Theme.radiusSmall
            color: Theme.nightWell
            border.color: Theme.nightLine

            Row {
                id: cells

                anchors.centerIn: parent

                Readout {
                    id: measureCell

                    objectName: "measureReadout"
                    caption: qsTr("Measure")
                    interactive: root.hasScore
                    onClicked: root.commandsRequested()
                    highlighted: true
                    value: root.playingMeasure
                    rest: root.compact ? "" : " / " + root.document.measureCount
                    widest: root.compact ? "8888" : "8888 / 8888"
                    tip: qsTr("Measure") + " / " + root.document.measureCount + " · "
                         + qsTr("Go to a measure or section")
                }
                Rectangle {
                    visible: timeCell.visible
                    width: 1
                    height: Theme.toolSmall
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.nightLine
                }
                Readout {
                    id: timeCell

                    objectName: "timeReadout"
                    caption: qsTr("Time")
                    interactive: root.hasScore
                    onClicked: root.commandsRequested()
                    value: root.clock(root.playback.position)
                    rest: root.compact ? "" : " / " + root.clock(root.document.duration)
                    widest: root.compact ? "888:88" : "888:88 / 888:88"
                    tip: qsTr("Time") + " / " + root.clock(root.document.duration) + " · "
                         + qsTr("Go to a measure or section")
                }
                Rectangle {
                    visible: tempoCell.visible
                    width: 1
                    height: Theme.toolSmall
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.nightLine
                }
                Readout {
                    id: tempoCell

                    objectName: "tempoReadout"
                    caption: qsTr("Tempo")
                    alignSuffix: true
                    interactive: root.hasScore
                    active: tempoMapLoader.item !== null && tempoMapLoader.item.opened
                    value: root.bpm(root.playingTempo)
                    rest: " BPM"
                    widest: "8888 BPM"
                    tip: KeyMap.tip(ActionLabels.tempoMap, KeyMap.labels["edit.tempoMap"] ?? "")
                         + "\n" + qsTr("Playback at %1 %. Open to edit the tempo saved in the song.")
                             .arg(root.document.speed)
                    onClicked: {
                        if (tempoCell.wasActiveOnPress) {
                            tempoCell.wasActiveOnPress = false;
                            return;
                        }
                        root.toggleTempoMap();
                    }
                }
            }

            Loader {
                id: tempoMapLoader

                active: false
                sourceComponent: TempoMapPopover {
                    objectName: "tempoMapPopover"
                    parent: playButton
                    remember: root.remember
                    transportHeight: root.height - root.timelineHeight
                    reading: visible ? root.bpm(root.writtenTempo) : ""
                    effectiveReading: visible ? root.bpm(root.playingTempo) : ""
                    unitGlyph: {
                        if (!visible)
                            return "";
                        const t = root.writtenTempo, position = root.playback.position;
                        return meter.beatSymbol();
                    }
                    document: root.document
                    playback: root.playback
                    currentMeasure: Math.max(0, root.playingMeasure - 1)
                }
            }
        }

        // Leave the search icon beside practice if the menus need the full row.
        RowLayout {
            id: rightGroup

            anchors.right: parent.right
            anchors.rightMargin: root.edgeRight + root.searchReserve
            height: parent.height
            spacing: root.rightGap

            Item {
                id: practiceCapsule

                objectName: "practiceTools"
                visible: root.hasScore
                implicitWidth: practice.implicitWidth + 2
                implicitHeight: Theme.control

                PracticeControls {
                    id: practice

                    anchors.centerIn: parent
                    insideCapsule: false
                    document: root.document
                    playback: root.playback
                    compact: root.compact || coreWidth + toggles + 2 + root.searchReserve
                             + root.edgeRight + root.fontSlack > root.wingWidth
                }
            }
        }
    }
}
