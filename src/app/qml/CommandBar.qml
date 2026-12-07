// SPDX-License-Identifier: AGPL-3.0-or-later
// The command bar across the top of the window, dark in every theme: the mark
// and the menus, the file tools, the transport with its readings and the
// practice controls, the command palette and the panels. Its lower edge is
// the song string. In a narrow window the file tools go first, then the tempo
// and the time, then the metronome and the count-in, and the measure last.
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
    /// The menus: an AppMenuBar, placed beside the mark.
    property alias menus: menuSlot.data
    /// Whether the song and tracks panel shows, the note effects palette and
    /// the tuner.
    property bool songPaneShown: false
    property bool paletteShown: false
    property bool tunerShown: false

    signal openRequested
    signal saveRequested
    signal songPaneToggled
    signal paletteToggled
    signal tunerRequested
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

    readonly property string commandKeys: KeyMap.labels["help.findCommand"] ?? ""
    readonly property real wellEdge: 2
    readonly property real fileHeaderCost: 13
    readonly property real editFilesCost: 3 * 30 + 2 * files.spacing
    readonly property real openFileCost: 30
    readonly property real measureCost: hasScore ? measureCell.implicitWidth + wellEdge + transport.spacing : 0
    readonly property real togglesCost: hasScore ? practice.toggles : 0
    readonly property real timeCost: hasScore ? timeCell.implicitWidth + 1 : 0
    readonly property real tempoCost: hasScore ? tempoCell.implicitWidth + 1 : 0
    readonly property real compactSearchWidth: 30
    readonly property real wideSearchWidth: Math.ceil(10 + 16 + 6 + searchLabelMetrics.advanceWidth
                                                      + (commandKeys.length > 0
                                                         ? 6 + searchKeyMetrics.advanceWidth : 0) + 10)
    readonly property real workspaceWidth: (hasScore ? 2 * (30 + 2) : 0) + 30 + 2
    readonly property real panelsBaseWidth: compactSearchWidth + panels.spacing + 1 + panels.spacing
                                            + workspaceWidth

    // What always shows, plus an independent greedy budget so optional readouts
    // and file tools stay visible as long as they fit individually.
    readonly property real baseNeeded: Math.ceil(10 + mark.Layout.preferredWidth + 8 + menuSlot.implicitWidth + 16
                                                 + (hasScore ? transportCore.implicitWidth + practice.coreWidth + 2
                                                               + transport.spacing
                                                             : 0)
                                                 + panelsBaseWidth + 8 + 4)
    readonly property real budget0: Math.max(0, width - baseNeeded)
    readonly property bool showMeasure: hasScore && budget0 >= measureCost
    readonly property real budget1: showMeasure ? budget0 - measureCost : budget0
    readonly property real editFilesNeeded: hasScore ? fileHeaderCost + editFilesCost : 0
    readonly property bool showEditFiles: hasScore && budget1 >= editFilesNeeded
    readonly property real budget2: showEditFiles ? budget1 - editFilesNeeded : budget1
    // Metronome and count-in require the measure readout to stay visible first.
    readonly property bool showToggles: showMeasure && budget2 >= togglesCost
    readonly property real budget3: showToggles ? budget2 - togglesCost : budget2
    readonly property bool showTime: showMeasure && budget3 >= timeCost
    readonly property real budget4: showTime ? budget3 - timeCost : budget3
    readonly property bool showTempo: showMeasure && budget4 >= tempoCost
    readonly property real budget5: showTempo ? budget4 - tempoCost : budget4
    readonly property real openFileNeeded: openFileCost + (showEditFiles ? files.spacing : fileHeaderCost)
    readonly property bool showOpenFile: budget5 >= openFileNeeded
    readonly property real budget6: showOpenFile ? budget5 - openFileNeeded : budget5
    readonly property bool showSearchLabel: budget6 >= Math.max(0, wideSearchWidth - compactSearchWidth)

    implicitHeight: 44
    color: Theme.night

    TextMetrics {
        id: searchLabelMetrics

        font.pixelSize: Theme.fontSmall
        text: qsTr("Find…")
    }

    TextMetrics {
        id: searchKeyMetrics

        font.pixelSize: Theme.fontCaption
        text: root.commandKeys
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 8
        spacing: 0

        Logo {
            id: mark

            Layout.preferredHeight: 24
            Layout.preferredWidth: 24 * aspect
            Layout.rightMargin: 8
            named: false
            color: Theme.pearl
            bracketColor: Theme.lilac
        }

        Item {
            id: menuSlot

            objectName: "menus"
            implicitWidth: children.length > 0 ? children[0].implicitWidth : 0
            implicitHeight: children.length > 0 ? children[0].implicitHeight : 0
        }

        Rectangle {
            visible: files.visible
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            width: 1
            height: 16
            color: Theme.nightLine
        }

        Row {
            id: files

            objectName: "fileTools"
            visible: root.showOpenFile || (root.hasScore && root.showEditFiles)
            spacing: 2

            BarTool {
                visible: root.showOpenFile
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

        Item {
            Layout.fillWidth: true
            Layout.minimumWidth: 8
        }

        // The transport: to the start, play, and where the song is.
        Row {
            id: transport

            objectName: "transport"
            visible: root.hasScore
            spacing: 8

            Row {
                id: transportCore

                anchors.verticalCenter: parent.verticalCenter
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
                    ToolTip.delay: 600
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

            // The readings, each in its cell.
            Rectangle {
                id: well

                anchors.verticalCenter: parent.verticalCenter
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
                        symbol: ""
                        value: "= " + root.playingTempo
                        widest: "= 888"
                        tip: root.document.speed === 100
                             ? qsTr("Tempo")
                             : qsTr("Tempo at %1 % of the speed written").arg(root.document.speed)
                    }
                }
            }

            Rectangle {
                id: practiceCapsule

                anchors.verticalCenter: parent.verticalCenter
                width: practice.implicitWidth + 2
                height: Theme.control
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
        }

        Item {
            Layout.fillWidth: true
            Layout.minimumWidth: 8
        }

        Row {
            id: panels

            objectName: "panelTools"
            spacing: 8

            AbstractButton {
                id: commandsButton

                objectName: "commandsButton"
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: root.showSearchLabel ? root.wideSearchWidth : root.compactSearchWidth
                implicitHeight: root.showSearchLabel ? Theme.control : Theme.toolSmall
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                Accessible.name: qsTr("Find a command")
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: KeyMap.tip(qsTr("Find a command"), root.commandKeys)
                onClicked: root.commandsRequested()

                contentItem: Row {
                    anchors.centerIn: parent
                    spacing: 6

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16
                        height: 16
                        path: Icons.search
                        color: Theme.pearlSoft
                    }
                    Label {
                        visible: root.showSearchLabel
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Find…")
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        color: Theme.pearlSoft
                    }
                    Label {
                        visible: root.showSearchLabel && root.commandKeys.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.commandKeys
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.faint
                    }
                }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: commandsButton.down ? Theme.nightPressed
                                               : commandsButton.hovered ? Theme.nightHover
                                                                        : root.showSearchLabel
                                                                          ? Theme.nightWell : "transparent"
                    border.width: commandsButton.visualFocus ? 2 : root.showSearchLabel ? 1 : 0
                    border.color: commandsButton.visualFocus ? Theme.lilac : Theme.nightLine
                }
            }

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 16
                color: Theme.nightLine
            }

            Rectangle {
                id: workspaceCapsule

                anchors.verticalCenter: parent.verticalCenter
                width: workspaceRow.implicitWidth + 2
                height: Theme.control
                radius: Theme.radiusSmall
                color: Theme.nightWell
                border.color: Theme.nightLine

                Row {
                    id: workspaceRow

                    anchors.centerIn: parent
                    spacing: 2

                    BarTool {
                        visible: root.hasScore
                        iconPath: Icons.panelLeft
                        tip: qsTr("Note effects")
                        keys: KeyMap.labels["view.noteEffects"] ?? ""
                        checked: root.paletteShown
                        onClicked: root.paletteToggled()
                    }
                    BarTool {
                        visible: root.hasScore
                        iconPath: Icons.panelRight
                        tip: qsTr("Song and tracks")
                        keys: KeyMap.labels["view.songAndTracks"] ?? ""
                        // Bound, not checkable: the panel also closes by itself.
                        checked: root.songPaneShown
                        onClicked: root.songPaneToggled()
                    }
                    BarTool {
                        iconPath: Icons.tuner
                        tip: qsTr("Tuner")
                        keys: KeyMap.labels["view.tuner"] ?? ""
                        checked: root.tunerShown
                        onClicked: root.tunerRequested()
                    }
                }
            }
        }
    }
}
