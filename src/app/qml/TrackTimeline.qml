// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks in time, beside their mix: the ruler, where each one plays and,
// once zoomed in, the whole song in little to move through it (ADR-0492).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property real position
    required property real speed
    required property bool playing
    readonly property TimeAxis axis: trackAxis
    property bool fitted: true
    required property real rowHeight
    required property real scroll
    /// Where the rows start and end, under the ruler and over the map.
    required property real header
    required property real floor
    required property int count
    /// Each track's volume over its notes, where it changes.
    property bool volumes: true
    readonly property bool mapped: !fitted && trackAxis.duration > trackAxis.span + 1e-6
    readonly property real mapHeight: Theme.scaled(20)
    /// How wide the song is painted. Fitted, it is stretched from there to the
    /// room while an edge moves, and painted once as that stops or a tenth away:
    /// every step of the way painted every note and measure number.
    property real paintedWidth: 0

    signal seek(int track, real seconds)
    signal menuRequested(int track)
    signal rowResizeStarted(int rowIndex)
    signal rowResizeUpdated(real deltaY)
    signal rowResizeReset()

    clip: true

    // The same song and clock as the piano roll, with its own zoom so
    // fitting the arrangement never moves the note editor.
    function fit() {
        if (fitted && trackAxis.width > 0 && trackAxis.duration > 0)
            trackAxis.showWholeSong();
    }
    function showAll() {
        fitted = true;
        fit();
    }
    /// Zooms with the time `x` pixels in staying there; out to the whole song,
    /// it is fitted again.
    function zoom(factor: real, x: real) {
        paintAtWidth();
        fitted = false;
        axis.zoomAround(factor, x);
        if (axis.span >= axis.duration * 0.98)
            showAll();
    }
    function roll(wheel: var) {
        const delta = wheel.angleDelta.x || wheel.angleDelta.y;
        if (wheel.modifiers & Qt.ControlModifier)
            zoom(Math.pow(1.25, delta / 120), wheel.x * width / time.width);
        else
            axis.scrollBy(-delta / 120 * axis.span / 8);
    }

    TimeAxis {
        id: trackAxis

        objectName: "tracksAxis"
        document: root.document
        position: root.position
        positionSpeed: root.speed
        following: root.playing && root.visible
        onTimeChanged: root.fit()
    }

    // Update the viewport and scale together, before the next panel frame.
    function paintAtWidth() {
        if (paintedWidth === width)
            return;
        paintedWidth = width;
        if (fitted && trackAxis.duration > 0 && width > 0)
            trackAxis.fitToWidth(width);
        else
            trackAxis.width = width;
    }
    Component.onCompleted: paintAtWidth()
    onWidthChanged: {
        if (!edgeMoves.running || !fitted || Math.abs(width - paintedWidth) > paintedWidth / 10)
            paintAtWidth();
        edgeMoves.restart();
    }

    Timer {
        id: edgeMoves

        objectName: "tracksEdgeMoves"
        interval: 150
        onTriggered: root.paintAtWidth()
    }

    // All that is placed by time, in the pixels it is painted at.
    Item {
        id: time

        width: root.paintedWidth
        height: root.height
        transform: Scale {
            xScale: root.paintedWidth > 0 ? root.width / root.paintedWidth : 1
        }

        TimeRuler {
            width: parent.width
            height: Theme.ruler
            axis: root.axis
            ink: Theme.inkSoft
            tick: Theme.faint
            section: Theme.accentInk
            font.pixelSize: Theme.fontCaption
        }

        TimeGrid {
            y: root.header
            width: parent.width
            height: notes.height
            axis: root.axis
            measureLine: Theme.line
            beatLine: Qt.alpha(Theme.line, 0.45)
        }

        // Under the notes and apart from them: the caret's measure and the
        // selection move without painting a note again.
        TrackWashes {
            objectName: "tracksWashes"
            y: notes.y
            width: notes.width
            height: notes.height
            axis: root.axis
            selectedFrom: root.document?.hasSelection ? root.document.selectionFirst : -1
            selectedTo: root.document?.hasSelection ? root.document.selectionLast : -1
            rangeTint: Qt.alpha(Theme.accent, 0.18)
            currentMeasure: root.document ? root.document.caretMeasure : -1
            highlight: Qt.alpha(Theme.accent, 0.08)
        }

        TrackOverview {
            id: notes

            objectName: "tracksOverview"
            y: root.header
            width: parent.width
            height: Math.max(0, root.floor - y)
            axis: root.axis
            hues: Theme.trackHues
            ink: Theme.ink
            quiet: Theme.inkSoft
            volumes: root.volumes
            currentTrack: root.document ? root.document.caretTrack : -1
            rowHeight: root.rowHeight
            scroll: root.scroll
        }

        MouseArea {
            property int resizingRow: -1
            property real resizeStartY: 0
            property bool seeking: false

            function boundaryRowAt(y: real): int {
                if (y < root.header || root.rowHeight <= 0 || root.count <= 0)
                    return -1;
                const contentY = y - root.header + root.scroll;
                const nearest = Math.round(contentY / root.rowHeight);
                if (nearest < 1 || nearest > root.count)
                    return -1;
                return Math.abs(contentY - nearest * root.rowHeight) <= 3.5 ? nearest - 1 : -1;
            }
            /// The track at `y`, -1 on the ruler and under the last one.
            function trackAt(y: real): int {
                const row = y < root.header ? -1 : Math.floor((y - root.header + root.scroll) / root.rowHeight);
                return row < root.count ? row : -1;
            }

            width: parent.width
            height: Math.max(0, root.floor)
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            preventStealing: pressed
            cursorShape: resizingRow >= 0 || boundaryRowAt(mouseY) >= 0 ? Qt.SizeVerCursor
                       : mouseY < root.header ? Qt.PointingHandCursor : Qt.ArrowCursor
            Accessible.ignored: true
            onPressed: mouse => {
                seeking = false;
                if (mouse.button === Qt.RightButton) {
                    const track = trackAt(mouse.y);
                    if (track >= 0)
                        root.menuRequested(track);
                    return;
                }
                const row = boundaryRowAt(mouse.y);
                if (row >= 0) {
                    resizingRow = row;
                    resizeStartY = mapToItem(null, mouse.x, mouse.y).y;
                    root.rowResizeStarted(row);
                } else {
                    seeking = true;
                    root.seek(trackAt(mouse.y), root.axis.seekAt(mouse.x));
                }
            }
            onPositionChanged: mouse => {
                if (resizingRow >= 0)
                    root.rowResizeUpdated(mapToItem(null, mouse.x, mouse.y).y - resizeStartY);
                else if (pressed && seeking)
                    root.seek(-1, root.axis.seekAt(Math.max(0, Math.min(width, mouse.x))));
            }
            onReleased: resizingRow = -1
            onCanceled: resizingRow = -1
            onDoubleClicked: mouse => {
                if (mouse.y < root.header) {
                    root.showAll();
                } else if (boundaryRowAt(mouse.y) >= 0) {
                    resizingRow = -1;
                    root.rowResizeReset();
                }
            }
            onWheel: wheel => {
                if (wheel.modifiers & (Qt.ControlModifier | Qt.ShiftModifier) || wheel.y < root.header
                        || wheel.angleDelta.x)
                    root.roll(wheel);
                else
                    wheel.accepted = false;
            }
        }

        // The whole song, with what shows of it: dragged it moves the view, and by
        // an end of the frame it zooms.
        Loader {
            id: map

            active: root.mapped
            y: root.floor
            width: parent.width
            height: root.mapHeight

            sourceComponent: Rectangle {
                id: song

                readonly property real perSecond: root.axis.duration > 0 ? width / root.axis.duration : 0

                objectName: "tracksMap"
                color: Theme.bar
                activeFocusOnTab: true
                Accessible.role: Accessible.ScrollBar
                Accessible.name: qsTr("The whole song")
                Keys.onLeftPressed: root.axis.scrollBy(-root.axis.span / 4)
                Keys.onRightPressed: root.axis.scrollBy(root.axis.span / 4)

                TrackOverview {
                    anchors.fill: parent
                    map: true
                    axis: root.axis
                    hues: Theme.trackHues
                }
                Rectangle {
                    width: parent.width
                    height: 1
                    color: Theme.line
                }
                Rectangle {
                    id: frame

                    objectName: "tracksMapFrame"
                    x: root.axis.start * song.perSecond
                    y: 2
                    width: Math.max(8, Math.min(root.axis.span * song.perSecond, song.width - x))
                    height: parent.height - 4
                    radius: 4
                    color: Theme.accentWash
                    border.width: song.activeFocus ? 2 : 1.5
                    border.color: Theme.accentInk
                }
                MouseArea {
                    /// 1 and 2 for an end of the frame, 0 for the frame, -1 for none.
                    property int held: -1
                    property real grip: 0
                    property real from: 0
                    property real to: 0

                    function endAt(x: real): int {
                        return Math.abs(x - frame.x) < 7 ? 1 : Math.abs(x - frame.x - frame.width) < 7 ? 2 : 0;
                    }

                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    Accessible.ignored: true
                    cursorShape: (pressed ? held : endAt(mouseX)) > 0 ? Qt.SizeHorCursor : Qt.PointingHandCursor
                    onPressed: mouse => {
                        held = endAt(mouse.x);
                        if (held === 0 && (mouse.x < frame.x || mouse.x > frame.x + frame.width))
                            root.axis.scrollTo(mouse.x / song.perSecond - root.axis.span / 2);
                        from = root.axis.start;
                        to = from + root.axis.span;
                        grip = mouse.x / song.perSecond - from;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = Math.max(0, Math.min(root.axis.duration, mouse.x / song.perSecond));
                        if (held === 0) {
                            root.axis.scrollTo(mouse.x / song.perSecond - grip);
                            return;
                        }
                        // Two seconds at least between the ends.
                        const left = held === 1 ? Math.max(0, Math.min(at, to - 2)) : from;
                        const right = held === 2 ? Math.max(at, from + 2) : to;
                        root.axis.zoomAround(root.axis.span / (right - left), 0);
                        root.axis.scrollTo(left);
                    }
                    onDoubleClicked: root.showAll()
                    onWheel: wheel => root.roll(wheel)
                }
            }
        }

        // Where playback stands.
        Item {
            visible: root.axis.cursorShown
            x: root.axis.cursorX
            y: Theme.scaled(20)
            height: root.floor - y

            Rectangle {
                x: -1
                width: 2
                height: parent.height
                color: Theme.beatInk
            }
            Icon {
                x: -width / 2
                y: -Theme.scaled(3)
                width: Theme.scaled(12)
                height: width
                solid: true
                path: Icons.trackMarker
                color: Theme.beatInk
            }
        }
    }
}
