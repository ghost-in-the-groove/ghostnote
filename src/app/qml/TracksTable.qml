// SPDX-License-Identifier: AGPL-3.0-or-later
// The Tracks tab as a table (ADR-0492): what each track is set to, written
// out so that they can be compared, and a click away from being changed.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property MeterHub meters
    /// The widest name, and the room of the pan's dial.
    required property real nameWidth
    required property real panSide
    /// The master's band over or under the rows.
    property real above: 0
    property real below: 0

    signal menuRequested(int track, Item under)
    signal coloursRequested(int track, Item under)
    signal soundRequested(int track, Item under)
    signal tuningRequested(int track)
    signal effectsRequested(int track)

    readonly property int count: list.count
    readonly property int rowHeight: count === 0 ? Theme.scaled(34)
        : Math.max(Theme.scaled(34), Math.min(Theme.scaled(46), Math.floor(list.height / count)))
    readonly property real pad: Theme.scaled(7)

    // Every column as wide as what it holds, and those of words share what is
    // left over; too narrow for them all, the table slides under its names.
    readonly property var columns: {
        const track = Math.max(Theme.scaled(150), Math.min(Theme.scaled(260), Theme.scaled(36) + nameWidth));
        const volume = Math.max(Theme.scaled(80), Math.min(Theme.scaled(170), width * 0.11)) + 48;
        const words = [widest("sound"), widest("tuning"), widest("effects")];
        const wide = [track + Theme.scaled(17), Theme.scaled(47) + 2 * pad, volume + 2 * pad,
                      panSide + Theme.scaled(6) + 36 + 2 * pad, words[0] + 2 * pad, words[1] + 2 * pad,
                      words[2] + 2 * pad];
        const spare = Math.max(0, width - wide.reduce((sum, w) => sum + w, 0)) / 3;
        let x = 0;
        return wide.map((w, at) => {
            const column = { x: x, width: Math.floor(w + (at > 3 ? spare : 0)) };
            x += column.width;
            return column;
        });
    }
    readonly property real total: columns[6].x + columns[6].width

    function show(index: int) {
        if (index >= 0 && index < list.count && list.height > 0)
            list.positionViewAtIndex(index, ListView.Contain);
    }
    function tuningOf(row: var): string {
        return row.fretted !== true ? "" : row.capo > 0 ? qsTr("%1 · capo %2").arg(row.tuning).arg(row.capo) : row.tuning;
    }
    function wordsOf(row: var, what: string): string {
        return what === "tuning" ? tuningOf(row)
             : what === "sound" ? row.program >= 0 ? row.sound : qsTr("Drum kit")
             : row.effects || qsTr("No effects");
    }
    function widest(what: string): real {
        let most = Theme.scaled(60);
        for (const row of document?.tracks ?? [])
            most = Math.max(most, ruler.advanceWidth(wordsOf(row, what)));
        return Math.min(Theme.scaled(190), Math.ceil(most) + Theme.scaled(28));
    }

    FontMetrics {
        id: ruler
        font.pixelSize: Theme.fontSmall
    }

    component Title: PlainLabel {
        required property int column

        x: root.columns[column].x + (column === 0 ? Theme.scaled(10) : root.pad)
        height: parent.height
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: Theme.fontCaption
        font.weight: Font.DemiBold
        color: Theme.inkSoft
    }
    /// A value in words, which opens what changes it.
    component Cell: AbstractButton {
        id: cell

        required property int column
        property bool opens: true
        property bool lit: false
        property bool soft: false

        x: root.columns[column].x + root.pad - Theme.scaled(6)
        width: Math.min(implicitWidth, root.columns[column].width - root.pad)
        height: Theme.scaled(26)
        leftPadding: Theme.scaled(6)
        rightPadding: Theme.scaled(opens ? 22 : 6)
        anchors.verticalCenter: parent?.verticalCenter
        focusPolicy: Qt.TabFocus
        hoverEnabled: true

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: cell.hovered || cell.pressed ? Theme.pressed : "transparent"
            border.width: cell.visualFocus ? 2 : 0
            border.color: Theme.accentInk

            Icon {
                visible: cell.opens && (cell.hovered || cell.lit || cell.visualFocus)
                x: parent.width - width - Theme.scaled(6)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(11)
                height: width
                lineWidth: 2.4
                path: Icons.chevronDown
                color: Theme.inkSoft
            }
        }
        contentItem: PlainLabel {
            text: cell.text
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontSmall
            color: cell.soft ? Theme.inkSoft : Theme.ink
            elide: Text.ElideRight
        }
    }

    Rectangle {
        id: titles

        width: parent.width
        height: Theme.scaled(28)
        color: Theme.bar
        clip: true

        Item {
            x: -list.contentX
            width: root.total
            height: parent.height

            Title { column: 1; text: qsTr("M / S") }
            Title { column: 2; text: qsTr("Volume") }
            Title { column: 3; text: qsTr("Pan") }
            Title { column: 4; text: qsTr("Sound") }
            Title { column: 5; text: qsTr("Tuning") }
            Title { column: 6; text: qsTr("Effects") }
        }
        Rectangle {
            width: root.columns[0].width
            height: parent.height
            color: Theme.bar

            Title { column: 0; text: qsTr("Track") }
        }
        Rectangle {
            y: parent.height - 1
            width: parent.width
            height: 1
            color: Theme.line
        }
    }

    ListView {
        id: list

        objectName: "tracksTableList"
        anchors.fill: parent
        anchors.topMargin: titles.height + root.above
        anchors.bottomMargin: root.below
        contentWidth: root.total
        flickableDirection: Flickable.HorizontalAndVerticalFlick
        clip: true
        cacheBuffer: root.rowHeight
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton
        model: root.document ? root.document.trackList : null

        ScrollBar.vertical: Scroll {}
        ScrollBar.horizontal: Scroll {}

        delegate: Rectangle {
            id: row

            required property int index
            required property var modelData

            readonly property color hue: Theme.trackHue(index)
            readonly property bool current: root.document.caretTrack === index
            readonly property bool heard: modelData.audible !== false
            readonly property color ground: current ? Qt.tint(Theme.bar, Qt.alpha(hue, Theme.dark ? 0.2 : 0.13))
                                                    : hover.hovered ? Qt.tint(Theme.bar, Theme.hover) : Theme.bar

            function rename() {
                name.rename();
            }

            objectName: "tracksTableRow"
            width: Math.max(list.width, root.total)
            height: root.rowHeight
            color: ground
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: current
            Keys.onSpacePressed: root.document.focusTrack(index)
            Keys.onReturnPressed: root.document.focusTrack(index)
            Keys.onEnterPressed: root.document.focusTrack(index)
            Keys.onMenuPressed: root.menuRequested(index, row)
            // F2, a command elsewhere, is the name's here.
            Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_F2 && event.modifiers === Qt.NoModifier
            Keys.onPressed: event => {
                if (event.key === Qt.Key_F2) {
                    event.accepted = true;
                    name.rename();
                }
            }

            HoverHandler {
                id: hover
            }
            TapHandler {
                onTapped: root.document.focusTrack(row.index)
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: root.menuRequested(row.index, null)
            }
            TrackHand {
                id: touch

                document: root.document
                channel: row.index
            }

            MuteSolo {
                x: root.columns[1].x + root.pad
                anchors.verticalCenter: parent.verticalCenter
                hand: touch
                info: row.modelData
            }
            TrackVolume {
                id: volume

                objectName: "trackVolume"
                x: root.columns[2].x + root.pad
                anchors.verticalCenter: parent.verticalCenter
                width: root.columns[2].width - 2 * root.pad
                height: Theme.scaled(26)
                hand: touch
                info: row.modelData
                tint: row.hue
                hub: root.meters
                active: row.heard && row.y < list.contentY + list.height && row.y + row.height > list.contentY
                showValue: true
                opacity: row.heard ? 1 : 0.45
            }
            TrackPan {
                id: panDial

                objectName: "trackPan"
                x: root.columns[3].x + root.pad
                anchors.verticalCenter: parent.verticalCenter
                width: root.panSide
                height: Theme.scaled(MixerStyle.dial === 3 ? 24 : 28)
                hand: touch
                info: row.modelData
                tint: row.hue
                opacity: row.heard ? 1 : 0.45
            }
            MixValue {
                objectName: "trackPanValue"
                visible: MixerStyle.showPanValue
                x: panDial.x + panDial.width + Theme.scaled(6)
                anchors.verticalCenter: parent.verticalCenter
                width: 36
                height: Theme.scaled(24)
                pan: true
                tint: row.hue
                value: panDial.value
                onCommit: v => panDial.commit(v)
                onMenuRequested: byKey => panDial.openMenu(byKey)
            }
            Cell {
                id: sound

                objectName: "trackSoundCell"
                column: 4
                text: root.wordsOf(row.modelData, "sound")
                enabled: row.modelData.program >= 0
                opens: enabled
                lit: row.current
                Accessible.name: qsTr("Sound: %1").arg(text)
                onClicked: root.soundRequested(row.index, sound)
            }
            Cell {
                objectName: "trackTuningCell"
                visible: row.modelData.fretted === true
                column: 5
                text: root.wordsOf(row.modelData, "tuning")
                lit: row.current
                Accessible.name: qsTr("Tuning and capo")
                onClicked: root.tuningRequested(row.index)
            }
            Cell {
                objectName: "trackEffectsCell"
                column: 6
                opens: false
                text: root.wordsOf(row.modelData, "effects")
                soft: !row.modelData.effects
                Accessible.name: qsTr("Track effects: %1").arg(row.modelData.name)
                onClicked: root.effectsRequested(row.index)
            }

            // The name stays as the rest slides under it.
            Rectangle {
                x: list.contentX
                width: root.columns[0].width
                height: parent.height
                color: row.ground

                Rectangle {
                    visible: row.current
                    width: 3
                    height: parent.height
                    color: row.hue
                }
                TrackTile {
                    id: tile

                    objectName: "lowerTrackColourTile"
                    x: Theme.scaled(10)
                    anchors.verticalCenter: parent.verticalCenter
                    size: Theme.scaled(28)
                    iconSize: Theme.scaled(20)
                    hue: row.hue
                    iconPath: Icons.instrument(row.modelData.icon ?? "")
                    trackName: row.modelData.name
                    glow: volume.glow
                    opacity: row.heard ? 1 : 0.45
                    Accessible.name: qsTr("Select %1").arg(row.modelData.name)
                    ToolTip.text: qsTr("%1 · Right-click to change colour or icon").arg(row.modelData.name)
                    onClicked: root.document.focusTrack(row.index)
                    Keys.onMenuPressed: root.coloursRequested(row.index, tile)

                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        // Its own press: the row's menu does not open over the colours.
                        gesturePolicy: TapHandler.ReleaseWithinBounds
                        onTapped: root.coloursRequested(row.index, tile)
                    }
                }
                TrackNameLabel {
                    id: name

                    x: tile.x + tile.width + Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - x - root.pad
                    height: Theme.scaled(22)
                    document: root.document
                    track: row.index
                    info: row.modelData
                    hue: row.hue
                    strong: row.current
                    opacity: row.heard || renaming ? 1 : 0.45
                }
            }
            Rectangle {
                y: parent.height - 1
                width: parent.width
                height: 1
                color: Theme.line
            }
            Rectangle {
                anchors.fill: parent
                visible: row.activeFocus
                color: "transparent"
                border.width: 2
                border.color: row.hue
            }
        }
    }
    function rename(track: int) {
        const row = list.itemAtIndex(track);
        if (row)
            row.rename();
    }
}
