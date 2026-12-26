// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's tracks (ADR-0492): each one's mix beside the shape of the
// song, or a table of what they are set to. The tracks share the height out,
// and the column of their mix shrinks what it shows before it hides any of it.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document

    /// The changes of a track's volume or pan ("volume" or "pan"), in the
    /// piano roll.
    signal mixLaneRequested(int track, string parameter)
    /// The tuning was clicked: open Track on that track's tuning.
    signal tuningRequested(int track)
    signal effectsRequested(int track)
    /// Ask the host window to open the Add track dialog.
    signal addTrackRequested()

    required property real position
    required property real speed
    required property bool playing
    required property MeterHub meters
    required property QtObject settings
    /// Where the master goes: "corner", beside the ruler, "top" or "bottom", or
    /// in `masterHost`, which keeps it alive when the header changes size.
    property string masterPlace: "corner"
    property Item masterHost: null
    /// The master's menu, under `under` or, for none, at the pointer.
    signal masterMenuRequested(Item under)
    signal seekRequested(real seconds)

    readonly property bool timeline: settings.timeline
    readonly property int count: document ? document.trackNames.length : 0
    readonly property int activeIndex: !document ? -1 : document.multiTrack ? document.caretTrack : document.track

    // The column of the mix: as wide as chosen, or a strip of icons where it
    // has no room for what it keeps to the last.
    readonly property int minimum: Theme.scaled(212)
    readonly property int maximum: Math.max(minimum, width - Theme.scaled(200))
    readonly property bool folded: timeline && (width < Theme.scaled(480) || settings.side < minimum)
    readonly property int side: !timeline ? width : folded ? Theme.scaled(56)
                                                           : Math.max(minimum, Math.min(maximum, settings.side))

    // The master beside the ruler, or in a band of its own.
    readonly property bool cornered: timeline && masterPlace === "corner" && !folded
    readonly property real band: Theme.scaled(34)
    readonly property real above: !masterHost && masterPlace === "top" ? band : 0
    readonly property real below: masterHost || above > 0 || cornered ? 0 : band
    readonly property real mapped: timelineLoader.item?.mapped ? timelineLoader.item.mapHeight : 0

    // Shared out between the tracks, or as chosen.
    readonly property int minRowHeight: 30
    readonly property int maxRowHeight: 140
    readonly property real rowsHeight: Math.max(0, height - Theme.ruler - above - below - mapped)
    readonly property int rowHeight: settings.rowHeight > 0
        ? Math.max(minRowHeight, Math.min(maxRowHeight, settings.rowHeight))
        : count === 0 ? minRowHeight
        : Math.max(Theme.scaled(30), Math.min(Theme.scaled(92), Math.floor(rowsHeight / count)))

    /// How wide the names are, whole, and the dial of the pan.
    readonly property real nameWidth: {
        let most = 0;
        for (const name of document?.trackNames ?? [])
            most = Math.max(most, Math.ceil(nameRuler.advanceWidth(name)));
        return most;
    }
    readonly property real panSide: Theme.scaled(MixerStyle.dial === 3 ? 52 : 24)

    // What a row shows: first the numbers go, then the volume narrows, then
    // the names turn short, one by one; only then go the effects and the pan,
    // and their room is the volume's. The mute, the solo and the volume stay
    // until the strip. A row tall enough takes its mix to a second line, where
    // it competes with no name.
    readonly property var plan: {
        const gap = Theme.scaled(6);
        const effects = Theme.scaled(24) + gap;
        const pan = panSide + gap;
        const numbers = 48 + (MixerStyle.showPanValue ? 36 + gap : 0);
        const short = Theme.scaled(58);
        const least = Theme.scaled(40);
        const whole = Math.max(short, Math.min(Theme.scaled(125), nameWidth));
        const room = side - Theme.scaled(114);
        const all = room >= whole + Theme.scaled(60) + pan + effects + numbers;
        if (folded)
            return { lines: 0, named: rowHeight >= Theme.scaled(44), numbers: false, pan: false, effects: false, mix: 0 };
        if (rowHeight >= Theme.scaled(56) && !all)
            return { lines: 2, named: true, numbers: side >= Theme.scaled(285), pan: true, effects: true,
                     mix: side - Theme.scaled(58) };
        const fits = room >= short + least + pan + effects;
        const rest = pan + effects + (all ? numbers : 0);
        return { lines: 1, named: true, numbers: all, pan: room >= short + least + pan, effects: fits,
                 mix: fits ? Math.max(least, Math.min(Theme.scaled(150), room - whole - rest)) + rest : room - short };
    }

    property real dragStartHeight: 0
    property real dragStartScroll: 0
    property int dragVisibleRows: 1

    function resizeSide(pixels: real) {
        settings.side = pixels < minimum - Theme.scaled(25) ? Theme.scaled(56)
                                                            : Math.round(Math.max(minimum, Math.min(maximum, pixels)));
    }
    /// By a key: the strip is one step from the least.
    function stepSide(step: int) {
        const next = side + step * Theme.scaled(16);
        resizeSide(next >= minimum ? next : step > 0 ? minimum : 0);
    }

    function resizeRowHeight(pixels: real) {
        settings.rowHeight = Math.round(Math.max(minRowHeight, Math.min(maxRowHeight, pixels)));
    }
    /// The height shared out again.
    function resetRowHeight() {
        settings.rowHeight = 0;
    }

    function beginRowResize(rowIndex: int) {
        dragStartHeight = rowHeight;
        dragStartScroll = Math.max(0, tracksView.contentY - tracksView.originY);
        dragVisibleRows = Math.max(1, Math.round(((rowIndex + 1) * dragStartHeight - dragStartScroll)
                                                 / dragStartHeight));
    }

    function updateRowResize(deltaY: real) {
        const next = Math.round(Math.max(minRowHeight,
                                         Math.min(maxRowHeight, dragStartHeight + deltaY / dragVisibleRows)));
        if (next === rowHeight)
            return;
        const anchorTrack = dragStartHeight > 0 ? dragStartScroll / dragStartHeight : 0;
        resizeRowHeight(next);
        if (dragStartScroll > 0 && tracksView.height > 0) {
            const maxScroll = Math.max(0, tracksView.count * next - tracksView.height);
            tracksView.contentY = tracksView.originY + Math.min(maxScroll, anchorTrack * next);
        }
    }

    function zoom(factor: real) {
        const time = timelineLoader.item as TrackTimeline;
        if (time)
            time.zoom(factor, time.width / 2);
    }
    function showWholeSong() {
        (timelineLoader.item as TrackTimeline)?.showAll();
    }

    // Out of sight it waits: it makes every row in one go, and the pane may be
    // being made ahead, in steps.
    property bool activeWaits: false

    function ensureActiveVisible() {
        activeWaits = !visible;
        if (activeWaits)
            return;
        // A list that grows does it once it is whole.
        if (tracksView.reach === Infinity && activeIndex >= 0 && activeIndex < tracksView.count
            && tracksView.height > 0)
            tracksView.positionViewAtIndex(activeIndex, ListView.Contain);
        (tableLoader.item as TracksTable)?.show(activeIndex);
    }

    onDocumentChanged: tracksView.reach = 0
    onActiveIndexChanged: ensureActiveVisible()
    onTimelineChanged: ensureActiveVisible()
    onVisibleChanged: {
        if (visible && activeWaits)
            ensureActiveVisible();
    }

    FontMetrics {
        id: nameRuler

        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
    }

    TracksMaster {
        id: master

        objectName: "tracksMaster"
        document: root.document
        meters: root.meters
        parent: root.masterHost ?? root
        // A band is over the edge of the mix, which has nothing to size in it.
        z: root.cornered ? 2 : 4
        y: root.masterHost || root.cornered ? 0
           : root.above > 0 ? (root.timeline ? Theme.ruler : Theme.scaled(28)) : root.height - height
        width: root.masterHost ? root.masterHost.width : root.cornered ? root.side : root.width
        height: root.masterHost ? root.masterHost.height : root.cornered ? Theme.ruler : root.band
        most: Math.min(width, Theme.scaled(520))
        onMenuRequested: under => root.masterMenuRequested(under)

        Rectangle {
            visible: !root.masterHost
            y: root.cornered || root.above > 0 ? parent.height - 1 : 0
            width: parent.width
            height: 1
            color: Theme.line
        }
    }

    ListView {
        id: tracksView

        /// How far down it has its rows. They come a few in each frame, as all
        /// at once would hold the window: `Infinity` once they are there.
        property real reach: 0

        function lengthen() {
            const until = Date.now() + 8;
            do {
                const first = reach === 0;
                reach += root.rowHeight;
                // From the chosen track, where the first rows would leave it out.
                if (first && (root.activeIndex + 1) * root.rowHeight > root.rowsHeight)
                    positionViewAtIndex(root.activeIndex, ListView.Beginning);
                forceLayout();
            } while (reach < root.rowsHeight && Date.now() < until);
            if (reach >= root.rowsHeight) {
                reach = Infinity;
                root.ensureActiveVisible();
            }
        }

        objectName: "lowerTracksList"
        visible: root.timeline
        y: Theme.ruler + root.above
        width: parent.width
        height: Math.min(reach, root.rowsHeight)
        clip: true
        // Tab reaches the row past the edge, which has to be made.
        cacheBuffer: root.rowHeight
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton
        model: root.document && root.timeline ? root.document.trackList : null

        onHeightChanged: root.ensureActiveVisible()
        onCountChanged: root.ensureActiveVisible()

        ScrollBar.vertical: Scroll {
            id: tracksScroll

            visible: tracksView.reach === Infinity
        }

        delegate: Rectangle {
            id: row

            required property int index
            required property var modelData

            readonly property color hue: Theme.trackHue(index)
            readonly property bool current: root.activeIndex === index
            readonly property bool heard: modelData.audible !== false
            readonly property bool inView: y < tracksView.contentY + tracksView.height
                                           && y + height > tracksView.contentY
            readonly property bool two: root.plan.lines === 2
            readonly property bool strip: root.plan.lines === 0
            /// The middle of its two lines, or of its one.
            readonly property real upper: height / 2 - (two ? Theme.scaled(14) : 0)
            readonly property real lower: height / 2 + (two ? Theme.scaled(14) : 0)
            readonly property real gap: Theme.scaled(two ? 8 : 7)
            readonly property real end: root.side - Theme.scaled(9)

            function rename() {
                name.rename();
            }

            objectName: "lowerTrackRow"
            width: tracksView.width
            height: root.rowHeight
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: current
            color: current ? Qt.alpha(hue, Theme.dark ? 0.16 : 0.11) : hover.hovered ? Theme.hover : "transparent"

            Keys.onSpacePressed: root.document.focusTrack(index)
            Keys.onReturnPressed: root.document.focusTrack(index)
            Keys.onEnterPressed: root.document.focusTrack(index)
            Keys.onMenuPressed: rowMenu.made().openFor(index, row)
            // F2, a command elsewhere, is the name's here.
            Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_F2 && event.modifiers === Qt.NoModifier && !strip
            Keys.onPressed: event => {
                if (event.key === Qt.Key_F2 && !strip) {
                    event.accepted = true;
                    name.rename();
                }
            }

            HoverHandler {
                id: hover
            }
            TapHandler {
                onTapped: point => {
                    if (point.position.x < root.side)
                        root.document.focusTrack(row.index);
                }
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: point => {
                    if (point.position.x < root.side)
                        rowMenu.made().openFor(row.index, null);
                }
            }
            TrackHand {
                id: touch

                document: root.document
                channel: row.index
            }
            TrackPeak {
                id: lamp

                visible: row.strip
                hub: root.meters
                point: "track:" + row.index
                active: row.inView && row.heard
            }

            Rectangle {
                visible: row.current
                width: 3
                height: parent.height
                color: row.hue
            }
            TrackTile {
                id: tile

                objectName: "lowerTrackColourTile"
                x: row.strip ? (root.side - width) / 2 : Theme.scaled(9)
                y: row.strip && root.plan.named ? (row.height - Theme.scaled(37)) / 2 : (row.height - height) / 2
                size: Theme.scaled(row.strip ? 24 : row.two ? 32 : root.rowHeight < Theme.scaled(36) ? 23 : 28)
                iconSize: Theme.scaled(row.strip ? 18 : row.two ? 22 : root.rowHeight < Theme.scaled(36) ? 17 : 20)
                hue: row.hue
                iconPath: Icons.instrument(row.modelData.icon ?? "")
                trackName: row.modelData.name
                glow: row.strip ? lamp.glow : volume.glow
                opacity: row.heard ? 1 : 0.45
                Accessible.name: qsTr("Select %1").arg(row.modelData.name)
                ToolTip.text: qsTr("%1 · Right-click to change colour or icon").arg(row.modelData.name)
                onClicked: root.document.focusTrack(row.index)
                Keys.onMenuPressed: trackColours.made().openFor(row.index, tile)

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    // Its own press: the row's menu does not open over the colours.
                    gesturePolicy: TapHandler.ReleaseWithinBounds
                    onTapped: trackColours.made().openFor(row.index, tile)
                }
            }
            TrackNameLabel {
                id: name

                visible: root.plan.named
                x: row.strip ? Theme.scaled(3) : tile.x + tile.width + row.gap
                y: row.strip ? tile.y + tile.height : row.upper - height / 2
                width: row.strip ? root.side - 2 * x : switches.x - x - row.gap
                height: Theme.scaled(row.strip ? 13 : 22)
                document: root.document
                track: row.index
                info: row.modelData
                hue: row.hue
                size: row.strip ? Theme.fontCaption : Theme.fontBody
                centred: row.strip
                strong: row.current
                editable: !row.strip
                opacity: row.heard || renaming ? 1 : 0.45
            }
            MuteSolo {
                id: switches

                visible: !row.strip
                x: row.end - (row.two ? 0 : root.plan.mix + row.gap) - 2 * half - 1
                y: row.upper - height / 2
                hand: touch
                info: row.modelData
            }
            TrackVolume {
                id: volume

                objectName: "trackVolume"
                visible: !row.strip
                x: row.end - root.plan.mix
                y: row.lower - height / 2
                width: Math.max(0, (root.plan.pan ? panDial.x - Theme.scaled(6) : row.end) - x)
                height: Theme.scaled(24)
                hand: touch
                info: row.modelData
                tint: row.hue
                hub: root.meters
                active: row.inView && row.heard
                showValue: root.plan.numbers
                opacity: row.heard ? 1 : 0.45
            }
            TrackPan {
                id: panDial

                objectName: "trackPan"
                visible: root.plan.pan
                x: (root.plan.numbers && MixerStyle.showPanValue ? panValue.x : root.plan.effects ? effects.x : row.end + Theme.scaled(6))
                   - Theme.scaled(6) - width
                y: row.lower - height / 2
                width: root.panSide
                height: Theme.scaled(24)
                hand: touch
                info: row.modelData
                tint: row.hue
                opacity: row.heard ? 1 : 0.45
            }
            MixValue {
                id: panValue

                objectName: "trackPanValue"
                visible: root.plan.numbers && MixerStyle.showPanValue
                x: effects.x - Theme.scaled(6) - width
                y: row.lower - height / 2
                width: 36
                height: Theme.scaled(24)
                pan: true
                tint: row.hue
                value: panDial.value
                onCommit: v => panDial.commit(v)
                onMenuRequested: byKey => panDial.openMenu(byKey)
            }
            IconButton {
                id: effects

                objectName: "rowEffectsButton"
                visible: root.plan.effects
                x: row.end - width
                y: row.lower - height / 2
                implicitWidth: Theme.scaled(24)
                implicitHeight: Theme.scaled(24)
                padding: Theme.scaled(3)
                iconPath: Icons.effectSliders
                opacity: row.modelData.effects || hovered || visualFocus ? 1 : 0.6
                tip: row.modelData.effects ? qsTr("Effects: %1").arg(row.modelData.effects) : qsTr("No effects")
                Accessible.name: qsTr("Track effects: %1").arg(row.modelData.name)
                onClicked: root.effectsRequested(row.index)
            }

            MouseArea {
                id: rowEdge

                property real pressedAt: 0

                objectName: "trackRowEdge"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 5
                z: 1
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeVerCursor
                Accessible.ignored: true
                onPressed: mouse => {
                    pressedAt = mapToItem(root, mouse.x, mouse.y).y;
                    root.beginRowResize(row.index);
                }
                onPositionChanged: mouse => {
                    if (pressed)
                        root.updateRowResize(mapToItem(root, mouse.x, mouse.y).y - pressedAt);
                }
                onDoubleClicked: root.resetRowHeight()
                ToolTip.visible: containsMouse && !pressed
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("Drag to change the height of the rows; double-click to share it out")
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: rowEdge.pressed || rowEdge.containsMouse ? 2 : 1
                color: rowEdge.pressed || rowEdge.containsMouse ? Theme.accentInk : Theme.line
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

    Timer {
        interval: 1
        repeat: true
        triggeredOnStart: true
        running: root.timeline && tracksView.reach < Infinity
        onTriggered: tracksView.lengthen()
    }

    Loader {
        id: timelineLoader

        active: root.timeline
        x: root.side
        width: Math.max(0, root.width - root.side - 8)
        height: root.height
        sourceComponent: TrackTimeline {
            document: root.document
            position: root.position
            speed: root.speed
            playing: root.playing
            volumes: root.settings.volumes !== false
            rowHeight: root.rowHeight
            scroll: tracksView.contentY - tracksView.originY
            count: tracksView.count
            header: tracksView.y
            floor: tracksView.y + root.rowsHeight
            onSeek: (track, seconds) => {
                if (track >= 0)
                    root.document.focusTrack(track);
                root.seekRequested(seconds);
            }
            onMenuRequested: track => rowMenu.made().openFor(track, null)
            onRowResizeStarted: rowIndex => root.beginRowResize(rowIndex)
            onRowResizeUpdated: deltaY => root.updateRowResize(deltaY)
            onRowResizeReset: root.resetRowHeight()
        }
    }

    Loader {
        id: tableLoader

        active: !root.timeline
        anchors.fill: parent
        sourceComponent: TracksTable {
            document: root.document
            meters: root.meters
            nameWidth: root.nameWidth
            panSide: root.panSide
            above: root.above
            below: root.below
            onMenuRequested: (track, under) => rowMenu.made().openFor(track, under)
            onColoursRequested: (track, under) => trackColours.made().openFor(track, under)
            onSoundRequested: (track, under) => {
                programMenu.made().track = track;
                programMenu.popup(under, 0, under.height + 4);
            }
            onTuningRequested: track => root.tuningRequested(track)
            onEffectsRequested: track => root.effectsRequested(track)
        }
    }

    ColumnLayout {
        objectName: "emptyTracksState"
        visible: root.count === 0
        anchors.centerIn: parent
        width: Math.min(parent.width - 24, Theme.scaled(260))
        spacing: 8

        PlainLabel {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No tracks yet")
            font.pixelSize: Theme.fontBody
            color: Theme.inkSoft
            wrapMode: Text.Wrap
        }
        TextButton {
            objectName: "emptyTracksAddButton"
            Layout.alignment: Qt.AlignHCenter
            iconPath: Icons.plus
            text: qsTr("Add track…")
            Accessible.name: qsTr("Add track")
            enabled: root.document !== null
            onClicked: root.addTrackRequested()
        }
    }

    // The height of the rows for the keyboard, at the edge of the first.
    MouseArea {
        id: rowBoundary

        readonly property real scrollOffset: Math.max(0, tracksView.contentY - tracksView.originY)
        readonly property int topRowIndex: root.rowHeight > 0 ? Math.floor(scrollOffset / root.rowHeight) : 0
        readonly property real boundaryY: tracksView.y + (topRowIndex + 1) * root.rowHeight - scrollOffset
        readonly property bool inViewport: root.timeline && tracksView.count > 0
                                           && boundaryY >= tracksView.y + 2
                                           && boundaryY <= tracksView.y + tracksView.height - 2

        property real pressedAt: 0

        objectName: "trackRowBoundary"
        visible: inViewport
        x: 0
        y: Math.round(boundaryY - height / 2)
        width: Math.max(0, root.width - (tracksScroll.visible ? tracksScroll.width : 0))
        height: 6
        z: 2
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeVerCursor
        activeFocusOnTab: true
        Accessible.role: Accessible.Separator
        Accessible.name: qsTr("Track row height")

        Keys.onUpPressed: root.resizeRowHeight(root.rowHeight - 4)
        Keys.onDownPressed: root.resizeRowHeight(root.rowHeight + 4)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) {
                root.resizeRowHeight(root.rowHeight + 4);
                event.accepted = true;
            } else if (event.key === Qt.Key_Minus || event.key === Qt.Key_Underscore) {
                root.resizeRowHeight(root.rowHeight - 4);
                event.accepted = true;
            } else if (event.key === Qt.Key_Home) {
                root.resizeRowHeight(root.minRowHeight);
                event.accepted = true;
            } else if (event.key === Qt.Key_End) {
                root.resizeRowHeight(root.maxRowHeight);
                event.accepted = true;
            } else if (event.key === Qt.Key_0) {
                root.resetRowHeight();
                event.accepted = true;
            }
        }
        onPressed: mouse => {
            pressedAt = mapToItem(root, mouse.x, mouse.y).y;
            root.beginRowResize(topRowIndex);
        }
        onPositionChanged: mouse => {
            if (pressed)
                root.updateRowResize(mapToItem(root, mouse.x, mouse.y).y - pressedAt);
        }
        onDoubleClicked: root.resetRowHeight()

        Rectangle {
            anchors.centerIn: parent
            width: parent.width
            height: rowBoundary.pressed || rowBoundary.activeFocus || rowBoundary.containsMouse ? 2 : 1
            color: height > 1 ? Theme.accentInk : "transparent"
        }
    }

    MouseArea {
        id: splitter

        property real pressedAt: 0
        property real sideAtPress: 0

        objectName: "trackSplitter"
        visible: root.timeline && root.width >= Theme.scaled(480)
        x: root.side - width / 2
        width: 10
        height: parent.height
        z: 3
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        activeFocusOnTab: true
        Accessible.role: Accessible.Separator
        Accessible.name: qsTr("Track controls width")
        onDoubleClicked: root.resizeSide(Theme.scaled(376))
        Keys.onLeftPressed: root.stepSide(-1)
        Keys.onRightPressed: root.stepSide(1)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                root.resizeSide(event.key === Qt.Key_Home ? root.minimum : root.maximum);
                event.accepted = true;
            }
        }
        onPressed: mouse => {
            pressedAt = mapToItem(root, mouse.x, 0).x;
            sideAtPress = root.side;
        }
        onPositionChanged: mouse => {
            if (pressed)
                root.resizeSide(sideAtPress + mapToItem(root, mouse.x, 0).x - pressedAt);
        }

        Rectangle {
            anchors.centerIn: parent
            width: splitter.pressed || splitter.activeFocus || splitter.containsMouse ? 2 : 1
            height: parent.height
            color: width > 1 ? Theme.accentInk : Theme.line
        }
    }

    LaterMenu {
        id: programMenu

        sourceComponent: ProgramMenu {
            document: root.document
        }
    }

    LaterMenu {
        id: trackColours

        sourceComponent: TrackColourPopup {
            document: root.document
        }
    }

    LaterMenu {
        id: rowMenu

        sourceComponent: TrackRowMenu {
            objectName: "lowerRowMenu"
            document: root.document
            names: !root.folded
            switches: !root.folded
            onLaneRequested: (track, parameter) => root.mixLaneRequested(track, parameter)
            onRenameRequested: track => {
                if (root.timeline)
                    (tracksView.itemAtIndex(track) as Item)?.["rename"]();
                else
                    (tableLoader.item as TracksTable)?.rename(track);
            }
        }
    }
}
