// SPDX-License-Identifier: AGPL-3.0-or-later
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
    required property real header
    required property int count
    property real navigationHeight: 0
    property bool navigationAbove: false
    readonly property real scrollHeight: bar.height
    readonly property real rulerHeight: header - (navigationAbove ? navigationHeight : 0)
    readonly property real overviewBottom: root.navigationHeight > 0
                                           ? Math.max(root.header, root.height - (navigationAbove ? 0 : navigationHeight))
                                           : root.height - bar.height
    signal seek(int track, real seconds)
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
    function resizeAxis() {
        if (fitted && trackAxis.duration > 0 && width > 0)
            trackAxis.fitToWidth(width);
        else
            trackAxis.width = width;
    }
    Component.onCompleted: resizeAxis()
    onWidthChanged: resizeAxis()

    TimeRuler {
        width: parent.width
        height: root.rulerHeight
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
        height: Math.max(0, root.overviewBottom - y)
        axis: root.axis
        hues: Theme.trackHues
        currentTrack: root.document ? root.document.caretTrack : -1
        rowHeight: root.rowHeight
        scroll: root.scroll
    }

    MouseArea {
        property int resizingRow: -1
        property real resizeStartY: 0
        property bool resized: false

        function boundaryRowAt(y: real): int {
            if (y < root.header || root.rowHeight <= 0 || root.count <= 0)
                return -1;
            const contentY = y - root.header + root.scroll;
            const nearest = Math.round(contentY / root.rowHeight);
            if (nearest < 1 || nearest > root.count)
                return -1;
            return Math.abs(contentY - nearest * root.rowHeight) <= 3.5 ? nearest - 1 : -1;
        }

        width: parent.width
        height: Math.max(0, root.overviewBottom)
        hoverEnabled: true
        preventStealing: resizingRow >= 0
        cursorShape: resizingRow >= 0 || boundaryRowAt(mouseY) >= 0 ? Qt.SizeVerCursor : Qt.ArrowCursor
        Accessible.ignored: true
        onPressed: mouse => {
            resized = false;
            const row = boundaryRowAt(mouse.y);
            if (row >= 0) {
                resizingRow = row;
                resizeStartY = mapToItem(null, mouse.x, mouse.y).y;
                root.rowResizeStarted(row);
            }
        }
        onPositionChanged: mouse => {
            if (pressed && resizingRow >= 0) {
                resized = true;
                root.rowResizeUpdated(mapToItem(null, mouse.x, mouse.y).y - resizeStartY);
            }
        }
        onReleased: {
            resizingRow = -1;
        }
        onCanceled: {
            resizingRow = -1;
        }
        onClicked: mouse => {
            if (resized || boundaryRowAt(mouse.y) >= 0)
                return;
            const row = mouse.y < root.header ? -1 : Math.floor((mouse.y - root.header + root.scroll) / root.rowHeight);
            root.seek(row < root.count ? row : -1, root.axis.seekAt(mouse.x));
        }
        onDoubleClicked: mouse => {
            if (mouse.y < root.header) {
                root.fitted = true;
                root.fit();
            } else if (boundaryRowAt(mouse.y) >= 0) {
                resizingRow = -1;
                root.rowResizeReset();
            }
        }
        onWheel: wheel => {
            const delta = wheel.angleDelta.x || wheel.angleDelta.y;
            if (wheel.modifiers & Qt.ControlModifier) {
                root.fitted = false;
                root.axis.zoomAround(Math.pow(1.25, delta / 120), wheel.x);
            } else if (wheel.y < root.header || wheel.angleDelta.x || (wheel.modifiers & Qt.ShiftModifier))
                root.axis.scrollBy(-delta / 120 * root.axis.span / 8);
            else
                wheel.accepted = false;
        }
    }

    Rectangle {
        id: navStrip

        objectName: "timelineNavStrip"
        visible: root.navigationHeight > 0
        y: root.navigationAbove ? root.rulerHeight : root.overviewBottom
        width: parent.width
        height: root.navigationHeight
        color: Theme.bar

        Rectangle {
            anchors.top: parent.top
            width: parent.width
            height: 1
            color: Theme.line
        }

        MouseArea {
            anchors.fill: parent
            Accessible.ignored: true
            onClicked: mouse => root.seek(-1, root.axis.seekAt(mouse.x))
            onDoubleClicked: {
                root.fitted = true;
                root.fit();
            }
            onWheel: wheel => {
                const delta = wheel.angleDelta.x || wheel.angleDelta.y;
                if (wheel.modifiers & Qt.ControlModifier) {
                    root.fitted = false;
                    root.axis.zoomAround(Math.pow(1.25, delta / 120), wheel.x);
                } else {
                    root.axis.scrollBy(-delta / 120 * root.axis.span / 8);
                }
            }
        }
    }

    Scroll {
        id: bar

        readonly property real total: Math.max(root.axis.duration, root.axis.start + root.axis.span)
        z: 1
        y: root.navigationHeight > 0
           ? Math.round(navStrip.y + (navStrip.height - height) / 2)
           : parent.height - height
        width: parent.width
        orientation: Qt.Horizontal
        Accessible.name: qsTr("Timeline scroll")
        size: total <= root.axis.span + 1e-8 ? 1 : root.axis.span / total
        Binding on position {
            when: !bar.pressed
            value: root.axis.start / Math.max(0.001, bar.total)
        }
        onPositionChanged: {
            if (pressed)
                root.axis.scrollTo(position * total);
        }
    }

    Rectangle {
        visible: root.axis.cursorShown
        x: root.axis.cursorX - 1
        height: root.navigationHeight > 0 ? root.height : bar.y
        width: 2
        color: Theme.success
    }
}
