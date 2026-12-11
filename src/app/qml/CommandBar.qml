// SPDX-License-Identifier: AGPL-3.0-or-later
// The command bar across the top of the window, dark in every theme, in two
// rows. The upper row is the menus alone. The lower row has the mark and the
// name, with the file tools, at the left; the transport (back to the start,
// play) centred on the window, with the readings of the measure, the time and
// the tempo in one pill beside it; the practice controls and the command
// palette's button at the right. Its lower edge is the song string, while the
// workspace panels live on the left and right rails. In a narrow window an
// independent greedy budget drops optional parts in priority order while
// keeping high-frequency tools visible.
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
    /// The menus: an AppMenuBar, in the upper row.
    property alias menus: menuSlot.data

    signal openRequested
    signal saveRequested
    /// Whether the command palette shows: its button is lit.
    property bool commandsShown: false

    /// The command palette's button (ADR-0135).
    signal commandsRequested

    /// The measure playback stands in, from 1; the caret's before the song
    /// has a sequence to play.
    readonly property int playingMeasure: {
        const played = hasScore ? document.measureAt(playback.position) : -1;
        return played >= 0 ? played + 1 : Math.max(1, document.caretMeasure + 1);
    }
    /// The tempo written there, at the speed it plays.
    readonly property int playingTempo: {
        if (!hasScore)
            return 0;
        const written = document.tempoAt(playingMeasure - 1).bpm;
        return Math.round((written > 0 ? written : document.tempo) * document.speed / 100);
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
    readonly property real menuRowHeight: 26
    readonly property real mainRowHeight: 44
    /// The room at the left and the right edge of the lower row.
    readonly property real edgeLeft: 10
    readonly property real edgeRight: 8
    /// The mark's height; the Logo is 72 x 70 alone and 281.6 x 70 with its name.
    readonly property real logoHeight: 28
    readonly property real markWidth: logoHeight * 72 / 70
    readonly property real nameWidth: logoHeight * 281.6 / 70
    /// Where the mark and the name end, from the bar's left edge: the song
    /// string keeps its start clear of them.
    readonly property real markRight: edgeLeft + logo.width
    readonly property string commandKeys: KeyMap.labels["help.findCommand"] ?? ""
    readonly property real wellEdge: 2
    /// Between the file tools and the transport, and between the readings and
    /// the practice controls; the transport and its readings.
    readonly property real zoneGap: 12
    readonly property real readingsGap: 8
    /// Between the practice controls and the command palette's button.
    readonly property real rightGap: 8
    readonly property real dividerWidth: 13
    readonly property real fileToolWidth: 30
    readonly property real nameCost: nameWidth - markWidth
    readonly property real editFilesCost: 3 * (fileToolWidth + files.spacing)
    readonly property real measureCost: hasScore ? readingsGap + measureCell.implicitWidth + wellEdge : 0
    readonly property real togglesCost: hasScore ? practice.toggles : 0
    readonly property real timeCost: hasScore ? timeCell.implicitWidth + 1 : 0
    readonly property real tempoCost: hasScore ? tempoCell.implicitWidth + 1 : 0
    // The palette's button: an icon in a narrow window, then a field with its
    // name and its keys, which grows to read as a field when there is room.
    readonly property real compactSearchWidth: 30
    readonly property real wideSearchWidth: Math.ceil(10 + 16 + 8 + searchLabelMetrics.advanceWidth
                                                      + (commandKeys.length > 0
                                                         ? 12 + searchKeyMetrics.advanceWidth + 10
                                                         : 0) + 6)
    readonly property real roomySearchWidth: Math.max(wideSearchWidth, 200)
    /// Room kept over what the parts measure, so that a font a little wider
    /// than the one measured (Linux's) still leaves them inside the bar.
    readonly property real fontSlack: 12

    // What always shows, plus an independent greedy budget so optional readouts
    // and file tools stay visible as long as they fit individually.
    readonly property real baseNeeded: Math.ceil(edgeLeft + markWidth + dividerWidth + fileToolWidth + zoneGap
                                                 + (hasScore ? transport.implicitWidth + zoneGap
                                                               + practice.coreWidth + 2 + rightGap
                                                             : 0)
                                                 + compactSearchWidth + edgeRight + fontSlack)
    readonly property real budget0: Math.max(0, width - baseNeeded)
    readonly property bool showMeasure: hasScore && budget0 >= measureCost
    readonly property real budget1: showMeasure ? budget0 - measureCost : budget0
    readonly property bool showEditFiles: hasScore && budget1 >= editFilesCost
    readonly property real budget2: showEditFiles ? budget1 - editFilesCost : budget1
    // Metronome and count-in require the measure readout to stay visible first.
    readonly property bool showToggles: showMeasure && budget2 >= togglesCost
    readonly property real budget3: showToggles ? budget2 - togglesCost : budget2
    readonly property bool showTime: showMeasure && budget3 >= timeCost
    readonly property real budget4: showTime ? budget3 - timeCost : budget3
    readonly property bool showTempo: showMeasure && budget4 >= tempoCost
    readonly property real budget5: showTempo ? budget4 - tempoCost : budget4
    // The name after the mark.
    readonly property bool showName: budget5 >= nameCost
    readonly property real budget6: showName ? budget5 - nameCost : budget5
    readonly property bool showSearchLabel: budget6 >= Math.max(0, wideSearchWidth - compactSearchWidth)
    readonly property bool roomySearch: budget6 >= roomySearchWidth - compactSearchWidth

    implicitHeight: menuRowHeight + mainRowHeight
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

    // The upper row: the menus, their names starting where the mark does.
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
            spacing: 0

            Logo {
                id: logo

                Layout.preferredHeight: root.logoHeight
                Layout.preferredWidth: root.logoHeight * aspect
                named: root.showName
                color: Theme.pearl
                bracketColor: Theme.lilac
            }

            Item {
                Layout.preferredWidth: root.dividerWidth
                Layout.preferredHeight: 16

                Rectangle {
                    anchors.centerIn: parent
                    width: 1
                    height: 16
                    color: Theme.nightLine
                }
            }

            Row {
                id: files

                objectName: "fileTools"
                spacing: 2

                BarTool {
                    iconPath: Icons.open
                    tip: qsTr("Open a score")
                    keys: KeyMap.labels["file.open"] ?? ""
                    onClicked: root.openRequested()
                }
                BarTool {
                    visible: root.hasScore && root.showEditFiles
                    enabled: root.document.modified || !root.document.savesInPlace
                    iconPath: Icons.save
                    tip: qsTr("Save")
                    keys: KeyMap.labels["file.save"] ?? ""
                    onClicked: root.saveRequested()
                }
                BarTool {
                    visible: root.hasScore && root.showEditFiles
                    enabled: root.document.canUndo
                    iconPath: Icons.undo
                    tip: root.document.canUndo ? qsTr("Undo %1").arg(root.document.undoName)
                                               : qsTr("Undo")
                    keys: KeyMap.labels["edit.undo"] ?? ""
                    onClicked: root.document.undo()
                }
                BarTool {
                    visible: root.hasScore && root.showEditFiles
                    enabled: root.document.canRedo
                    iconPath: Icons.redo
                    tip: root.document.canRedo ? qsTr("Redo %1").arg(root.document.redoName)
                                               : qsTr("Redo")
                    keys: KeyMap.labels["edit.redo"] ?? ""
                    onClicked: root.document.redo()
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
                const high = mainRow.width - root.edgeRight - rightGroup.implicitWidth - root.zoneGap
                             - (well.visible ? root.readingsGap + well.width : 0) - width;
                return Math.max(low, Math.min((mainRow.width - width) / 2, high));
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

                objectName: "playButton"
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 32
                implicitHeight: 32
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
            visible: root.showMeasure
            width: cells.implicitWidth + root.wellEdge
            height: Theme.control
            radius: Theme.radiusSmall
            color: Theme.nightWell
            border.color: Theme.nightLine

            Row {
                id: cells

                anchors.centerIn: parent

                Readout {
                    id: measureCell

                    objectName: "measureReadout"
                    iconPath: Icons.measure
                    value: root.playingMeasure
                    rest: " / " + root.document.measureCount
                    widest: "888 / 888"
                    tip: qsTr("Measure")
                }
                Rectangle {
                    visible: timeCell.visible
                    width: 1
                    height: 16
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.nightLine
                }
                Readout {
                    id: timeCell

                    objectName: "timeReadout"
                    visible: root.showTime
                    value: root.clock(root.playback.position)
                    rest: " / " + root.clock(root.document.duration)
                    widest: "88:88 / 88:88"
                    tip: qsTr("Time")
                }
                Rectangle {
                    visible: tempoCell.visible
                    width: 1
                    height: 16
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.nightLine
                }
                Readout {
                    id: tempoCell

                    objectName: "tempoReadout"
                    visible: root.showTempo
                    symbol: ""
                    value: "= " + root.playingTempo
                    widest: "= 888"
                    tip: root.document.speed === 100
                         ? qsTr("Tempo")
                         : qsTr("Tempo at %1 % of the speed written").arg(root.document.speed)
                }
            }
        }

        // The right edge: the practice controls, then the command palette's button.
        RowLayout {
            id: rightGroup

            anchors.right: parent.right
            anchors.rightMargin: root.edgeRight
            height: parent.height
            spacing: root.rightGap

            Rectangle {
                id: practiceCapsule

                objectName: "practiceTools"
                visible: root.hasScore
                implicitWidth: practice.implicitWidth + 2
                implicitHeight: Theme.control
                radius: Theme.radiusSmall
                color: Theme.nightWell
                border.color: Theme.nightLine

                PracticeControls {
                    id: practice

                    anchors.centerIn: parent
                    insideCapsule: true
                    document: root.document
                    playback: root.playback
                    compact: !root.showToggles
                }
            }

            Row {
                id: panels

                objectName: "panelTools"
                spacing: 8

                AbstractButton {
                    id: commandsButton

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
                        Label {
                            x: searchIcon.x + searchIcon.width + 8
                            width: Math.max(0, (keyCap.visible ? keyCap.x - 12 : parent.width - 6) - x)
                            anchors.verticalCenter: parent.verticalCenter
                            visible: root.showSearchLabel
                            text: qsTr("Find a command")
                            textFormat: Text.PlainText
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
            }
        }
    }
}
