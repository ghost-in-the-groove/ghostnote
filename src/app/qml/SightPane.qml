// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks in view (ADR-0492): one under another beside the score, each with
// its eye, how it is read and the mix touched while reading. It narrows to a
// strip of eyes, and its rows go down to one line when they do not fit.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    required property ScoreDocument document
    required property MeterHub meters

    signal closeRequested()
    signal laneRequested(int track, string parameter)
    signal told(string message)

    readonly property int count: document.trackNames.length
    readonly property int seen: document.multiTrack ? document.visibleTrackCount : Math.min(1, count)
    readonly property bool strip: width < Theme.scaled(150)
    readonly property int tall: Theme.scaled(strip ? 44 : 54)
    readonly property bool roomy: list.height >= count * tall
    /// Rows of one line or not, as chosen; "" follows what fits.
    property string rows: ""
    readonly property bool dense: rows.length > 0 ? rows === "dense" : !roomy
    readonly property int rowHeight: dense ? Theme.scaled(24) : tall

    // Where a row's parts go, the same in all: the room left over is the name's
    // and, once names are short, the volume's.
    readonly property bool wide: dense && !strip && width >= Theme.scaled(356)
    readonly property bool slim: dense && !strip && width <= Theme.scaled(257)
    readonly property bool panned: !strip && !slim
    readonly property bool readings: !strip && (!dense || wide)
    readonly property real eyeSide: Theme.scaled(dense && !strip ? 24 : 26)
    readonly property real eyeX: Theme.scaled(strip ? 6 : 7)
    readonly property real tileSide: Theme.scaled(dense ? 20 : strip ? 24 : 26)
    readonly property real tileX: eyeX + eyeSide + Theme.scaled(dense || strip ? 6 : 7)
    readonly property real nameX: tileX + tileSide + gap
    readonly property real gap: Theme.scaled(dense ? 6 : 7)
    readonly property real switchHalf: Theme.scaled(dense ? 21 : 24)
    readonly property real switchX: width - Theme.scaled(9) - 2 * switchHalf - 1
    readonly property real readingX: dense ? switchX - gap - 2 * Theme.scaled(24) - 1 : switchX
    // Over both lines where the row has two.
    readonly property real panSide: Theme.scaled(dense ? 22 : 34)
    readonly property real panX: (wide ? readingX : switchX) - gap - panSide
    readonly property real volumeEnd: (panned ? panX : switchX) - gap
    readonly property real volumeX: !dense ? nameX : slim ? nameX + Theme.scaled(58) + gap
        : volumeEnd - Math.max(Theme.scaled(44), Math.min(Theme.scaled(110),
                                                          width - Theme.scaled(16 + (wide ? 306 : 254))))
    readonly property real nameEnd: (dense ? volumeX : panX) - gap

    /// The hand on the eyes: whether it opens or closes those it goes over, and
    /// the last one it was on.
    property bool opening: false
    property int over: -1

    function pressEye(track: int, alone: bool) {
        over = -1;
        if (alone) {
            document.showOnlyTrack(track);
            return;
        }
        opening = !document.trackVisible(track);
        if (!opening && seen < 2) {
            told(qsTr("One track at least stays in view."));
            return;
        }
        document.setTrackVisible(track, opening);
        over = track;
    }
    /// A quick hand skips rows: every one on its way opens or closes.
    function dragEye(y: real) {
        if (over < 0)
            return;
        const to = Math.max(0, Math.min(count - 1, Math.floor(y / rowHeight)));
        while (over !== to) {
            over += Math.sign(to - over);
            document.setTrackVisible(over, opening);
        }
    }
    function read(track: int, view: int, other: int, on: bool) {
        if (!document.trackVisible(track)) {
            document.setTrackView(track, view);
            document.setTrackVisible(track, true);
        } else if (!on) {
            document.setTrackView(track, ScoreDocument.Both);
        } else if (document.trackView(track) === ScoreDocument.Both) {
            document.setTrackView(track, other);
        } else {
            told(qsTr("A track is read one way at least."));
        }
    }

    readonly property int current: document.caretTrack

    /// The eye pressed last: while it is held the rows stay under the pointer.
    property MouseArea held: null

    function showCurrent() {
        if (visible && current >= 0 && !held?.pressed)
            list.positionViewAtIndex(current, ListView.Contain);
    }
    onCurrentChanged: showCurrent()
    onVisibleChanged: showCurrent()

    color: Theme.bar
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Tracks in view")

    component Reading: IconButton {
        required property int track
        required property int view
        required property int other

        implicitWidth: Theme.scaled(24)
        implicitHeight: Theme.scaled(20)
        padding: Theme.scaled(1)
        Accessible.role: Accessible.CheckBox
        Accessible.checkable: true
        Accessible.checked: checked
        onClicked: root.read(track, view, other, checked)
    }

    Item {
        id: head

        width: parent.width
        height: Theme.panelRow

        IconButton {
            id: every

            objectName: "sightAllButton"
            visible: !root.strip
            x: Theme.scaled(7)
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: Theme.toolSmall
            implicitHeight: Theme.toolSmall
            padding: Theme.scaled(5)
            iconPath: Icons.eye
            enabled: root.count > 1
            checked: root.seen === root.count
            tip: checked ? qsTr("Back to the ones before") : qsTr("Show every track")
            onClicked: root.document.toggleAllTracks()
        }
        PlainLabel {
            id: title

            x: every.x + every.width + Theme.scaled(7)
            visible: root.width > Theme.scaled(268)
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("In view")
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
            Accessible.role: Accessible.Heading
        }
        PlainLabel {
            objectName: "sightCount"
            visible: !root.strip
            x: title.visible ? title.x + title.width + Theme.scaled(8) : title.x
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("%1 of %2").arg(root.seen).arg(root.count)
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        Row {
            x: root.strip ? (parent.width - width) / 2 : parent.width - width - Theme.scaled(6)
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            // Staves under one bracket: with one track at a time, only the
            // upper one stays lit.
            IconButton {
                id: several

                objectName: "sightSeveralButton"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                checked: root.document.multiTrack
                enabled: root.count > 1
                tip: checked ? qsTr("Every track with its eye open shows. Click for the chosen one only")
                             : qsTr("Only the chosen track shows. Click for every one with its eye open")
                Accessible.name: qsTr("Several tracks at once")
                Accessible.role: Accessible.CheckBox
                Accessible.checkable: true
                Accessible.checked: checked
                onClicked: root.document.multiTrack = !root.document.multiTrack

                component Part: Icon {
                    anchors.centerIn: parent
                    width: Theme.scaled(20)
                    height: width
                    lineWidth: 1.25
                    color: several.checked ? Theme.accentInk : Theme.ink
                }
                Part {
                    path: Icons.stavesBracket
                    lineWidth: 1.8
                }
                Part {
                    path: Icons.stavesUpper
                }
                Part {
                    path: Icons.stavesLower
                    opacity: several.checked ? 1 : 0.3

                    Behavior on opacity {
                        NumberAnimation {
                            duration: Theme.calm
                        }
                    }
                }
            }
            IconButton {
                objectName: "sightDenseButton"
                visible: !root.strip
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: Theme.scaled(5)
                iconPath: Icons.trackDensity
                checked: root.dense
                tip: checked ? qsTr("Back to rows of two lines") : qsTr("Squeeze the rows")
                // Back to what fits when that is what is asked for.
                onClicked: root.rows = root.dense === root.roomy ? "" : root.dense ? "tall" : "dense"
            }
            IconButton {
                objectName: "sightClose"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: Theme.scaled(5)
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.closeRequested()
            }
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

        objectName: "sightList"
        anchors.top: head.bottom
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        // Tab reaches the row past the edge, which has to be made.
        cacheBuffer: root.rowHeight
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton
        model: root.document.trackList
        onHeightChanged: root.showCurrent()

        ScrollBar.vertical: Scroll {
            visible: !root.strip
        }

        delegate: Rectangle {
            id: row

            required property int index
            required property var modelData

            readonly property color hue: Theme.trackHue(index)
            readonly property bool current: root.document.caretTrack === index
            readonly property bool shown: modelData.visible === true
            readonly property bool heard: modelData.audible !== false
            readonly property bool inView: y < list.contentY + list.height && y + height > list.contentY
            // The document's view changes with any track's.
            readonly property int reading: readingOf(root.document.view, root.document.mixedViews)
            /// The middle of the line its mix is on, and of the one its name is on.
            readonly property real upper: root.strip ? Theme.scaled(root.dense ? 12 : 15)
                                        : root.dense ? height / 2 : height / 2 - Theme.scaled(11.5)
            readonly property real lower: root.dense ? height / 2 : height / 2 + Theme.scaled(11.5)

            function readingOf(shared: var, mixed: var): int {
                return root.document.trackView(index);
            }
            function rename() {
                name.rename();
            }

            objectName: "sightRow"
            width: list.width
            height: root.rowHeight
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: current
            color: current ? Qt.alpha(hue, Theme.dark ? 0.19 : 0.13) : hover.hovered ? Theme.hover : "transparent"

            Keys.onSpacePressed: root.document.focusTrack(index)
            Keys.onReturnPressed: root.document.focusTrack(index)
            Keys.onEnterPressed: root.document.focusTrack(index)
            Keys.onMenuPressed: menu.made().openFor(index, row)
            // F2, a command elsewhere, is the name's here.
            Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_F2 && event.modifiers === Qt.NoModifier
            Keys.onPressed: event => {
                if (event.key === Qt.Key_F2) {
                    event.accepted = true;
                    if (root.strip)
                        root.told(qsTr("Widen the panel to change the name."));
                    else
                        name.rename();
                }
            }

            ToolTip.visible: root.strip && hover.hovered && !eye.hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: modelData.name

            HoverHandler {
                id: hover
                cursorShape: Qt.PointingHandCursor
            }
            TapHandler {
                onTapped: root.document.focusTrack(row.index)
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: menu.made().openFor(row.index, null)
            }

            Rectangle {
                visible: row.current
                width: 3
                height: parent.height
                color: row.hue
            }
            Rectangle {
                y: parent.height - 1
                width: parent.width
                height: 1
                color: Theme.line
                opacity: 0.55
            }

            TrackHand {
                id: touch

                document: root.document
                channel: row.index
            }
            TrackPeak {
                id: lamp

                visible: root.strip
                hub: root.meters
                point: "track:" + row.index
                active: row.inView && row.heard
            }

            IconButton {
                id: eye

                objectName: "sightEye"
                x: root.eyeX
                y: (root.strip ? row.upper : row.height / 2) - height / 2
                implicitWidth: root.eyeSide
                implicitHeight: Math.min(root.eyeSide, root.rowHeight - 2)
                padding: Math.max(0, (Math.min(width, height) - Theme.scaled(18)) / 2)
                // Marked, but only the chosen one shows now: open, and faint.
                iconPath: row.modelData.marked ? Icons.eye : Icons.eyeOff
                opacity: row.shown || hovered ? 1 : 0.6
                tip: KeyMap.tip(row.shown ? qsTr("Hide from the score") : qsTr("Show in the score"),
                                qsTr("Alt: only this one"))
                Accessible.name: (row.shown ? qsTr("Hide %1") : qsTr("Show %1")).arg(row.modelData.name)
                Accessible.role: Accessible.CheckBox
                Accessible.checkable: true
                Accessible.checked: row.shown
                onClicked: root.pressEye(row.index, false)

                // The press does it, and drawn down the column it goes on.
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    cursorShape: Qt.PointingHandCursor
                    Accessible.ignored: true
                    onPressed: mouse => {
                        root.held = this;
                        root.pressEye(row.index, (mouse.modifiers & Qt.AltModifier) !== 0);
                    }
                    onPressedChanged: if (!pressed)
                        root.showCurrent()
                    onPositionChanged: mouse => root.dragEye(mapToItem(list.contentItem, mouse.x, mouse.y).y
                                                             - list.originY)
                }
            }
            TrackTile {
                id: tile

                objectName: "sightTile"
                x: root.tileX
                y: (root.strip ? row.upper : row.height / 2) - height / 2
                size: root.tileSide
                iconSize: Theme.scaled(root.dense ? 15 : root.strip ? 18 : 19)
                focusPolicy: Qt.NoFocus
                Accessible.ignored: true
                hue: row.hue
                iconPath: Icons.instrument(row.modelData.icon ?? "")
                trackName: row.modelData.name
                hollow: !row.shown
                glow: root.strip ? lamp.glow : volume.glow
                opacity: row.heard ? 1 : 0.45
                ToolTip.text: row.modelData.name
                onClicked: root.document.focusTrack(row.index)
            }
            TrackNameLabel {
                id: name

                visible: !root.strip || !root.dense
                x: root.strip ? Theme.scaled(3) : root.nameX
                y: root.strip ? row.height - height - Theme.scaled(3) : row.upper - height / 2
                width: root.strip ? row.width - 2 * x : root.nameEnd - root.nameX
                height: Theme.scaled(root.strip ? 13 : 20)
                document: root.document
                track: row.index
                info: row.modelData
                hue: row.hue
                prefix: "sight"
                size: root.strip ? Theme.fontCaption : root.dense ? Theme.fontSmall : Theme.fontBody
                centred: root.strip
                strong: row.current
                editable: !root.strip
                ink: row.shown ? Theme.ink : Theme.inkSoft
                opacity: row.heard || renaming ? 1 : 0.45
            }
            TrackVolume {
                id: volume

                objectName: "sightVolume"
                visible: !root.strip
                x: root.volumeX
                y: row.lower - height / 2
                width: Math.max(0, root.volumeEnd - root.volumeX)
                height: Theme.scaled(20)
                hand: touch
                info: row.modelData
                tint: row.hue
                hub: root.meters
                active: row.inView && row.heard
                gentle: true
                opacity: row.heard ? 1 : 0.45
                onClicked: root.document.focusTrack(row.index)
            }
            TrackPan {
                objectName: "sightPan"
                visible: root.panned
                x: root.panX
                y: (row.height - height) / 2
                width: root.panSide
                height: root.panSide
                hand: touch
                info: row.modelData
                tint: row.hue
                gentle: true
                opacity: row.heard ? 1 : 0.45
                onClicked: root.document.focusTrack(row.index)
            }
            MuteSolo {
                visible: !root.strip
                x: root.switchX
                // Alone at its side, in the middle of the row.
                y: (row.modelData.fretted === true ? row.upper : row.height / 2) - height / 2
                hand: touch
                info: row.modelData
                prefix: "sight"
                half: root.switchHalf
                tall: Theme.scaled(19)
            }
            Loader {
                active: root.readings && row.modelData.fretted === true
                x: root.readingX
                y: row.lower - height / 2
                opacity: row.shown ? 1 : 0.5
                sourceComponent: Row {
                    spacing: 1

                    Reading {
                        objectName: "sightNotation"
                        track: row.index
                        view: ScoreDocument.Standard
                        other: ScoreDocument.Tablature
                        checked: row.reading !== ScoreDocument.Tablature
                        iconPath: Icons.notation
                        tip: qsTr("Notation")
                    }
                    Reading {
                        objectName: "sightTablature"
                        track: row.index
                        view: ScoreDocument.Tablature
                        other: ScoreDocument.Standard
                        checked: row.reading !== ScoreDocument.Standard
                        iconPath: Icons.tablature
                        tip: qsTr("Tablature")
                    }
                }
            }

            // Over its parts, which leave the pointer to it.
            Rectangle {
                anchors.fill: parent
                visible: row.activeFocus
                color: "transparent"
                border.width: 2
                border.color: row.hue
            }
        }
    }

    LaterMenu {
        id: menu

        objectName: "sightRowMenuLoader"
        sourceComponent: TrackRowMenu {
            objectName: "sightRowMenu"
            document: root.document
            sight: true
            names: !root.strip
            readings: root.readings
            switches: !root.strip
            onLaneRequested: (track, parameter) => root.laneRequested(track, parameter)
            onRenameRequested: track => (list.itemAtIndex(track) as Item)?.["rename"]()
        }
    }
}
