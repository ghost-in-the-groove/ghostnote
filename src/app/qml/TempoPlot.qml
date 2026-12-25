// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property TempoMapModel map
    required property AudioController playback
    signal edited(var result)
    signal inspect(int row)
    property real start: 0
    property real span: 1
    readonly property real plotWidth: Math.max(1, graph.width - 52)
    readonly property bool zoomed: span < 0.99999
    readonly property string hint: qsTr("Click the graph to add a point · Click the measure ruler to move playback")
    spacing: 4

    function reveal(measure: int) {
        const pos = graph.measureGuide(measure).position;
        if (pos < start || pos >= start + span)
            pan(pos - span / 2);
    }
    function pan(x: real) {
        start = Math.max(0, Math.min(1 - span, x));
    }
    function zoom(factor: real, anchor: real) {
        const old = span;
        span = Math.min(1, Math.max(Math.min(1, 4 / Math.max(1, map.measureCount)), old / factor));
        pan(start + (old - span) * anchor);
        badgeTimer.restart();
    }
    function fit() {
        span = 1;
        start = 0;
        badgeTimer.stop();
    }
    function seek(x: real, snap: bool) {
        const seconds = graph.secondsAtX(x, snap);
        if (seconds >= 0)
            playback.seek(seconds);
    }
    function cancel() {
        if (graph.previewActive)
            graph.cancelDrag();
        if (pointer.mode === "seek")
            playback.seek(pointer.origin);
        if (pointer.mode === "pan")
            pan(pointer.origin);
        pointer.mode = "";
        pointer.guide = null;
    }
    function place(x: real, y: real) {
        const guide = graph.guideAt(x, y);
        if (guide.occupied || guide.measure === undefined)
            return;
        if (playback.playingSong)
            playback.togglePlayback();
        edited(graph.addPointAtPosition(x, y));
    }

    PlainLabel {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        text: graph.previewActive ? graph.previewLabel
              : pointer.row === 0 && !pointer.ruler ? qsTr("Drag to edit")
              : pointer.row > 0 && !pointer.ruler ? qsTr("Drag to edit · Alt-click to remove")
              : pointer.guide ? qsTr("Measure %1 · %2 BPM · %3")
                  .arg(pointer.guide.measure + 1).arg(Math.round(pointer.guide.bpm * 10) / 10)
                  .arg(pointer.guide.occupied ? qsTr("Existing point") : qsTr("Click to add"))
              : pointer.ruler ? qsTr("Click or drag to move playback") : root.hint
    }

    TempoMapGraph {
        id: graph

        objectName: "tempoMapGraph"
        Layout.fillWidth: true
        Layout.preferredHeight: 214
        Layout.minimumHeight: 118
        model: root.map
        viewStart: root.start
        viewSpan: root.span
        lineColor: Theme.accent
        areaColor: Theme.accentWash
        gridColor: Theme.line
        textColor: Theme.inkSoft
        activePointColor: Theme.accent
        surfaceColor: Theme.surface
        Accessible.role: Accessible.Graphic
        Accessible.name: root.hint
        activeFocusOnTab: true
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal)
                root.zoom(2, 0.5);
            else if (event.key === Qt.Key_Minus)
                root.zoom(0.5, 0.5);
            else if (event.key === Qt.Key_Home || event.key === Qt.Key_0)
                root.fit();
            else if (event.key === Qt.Key_Left || event.key === Qt.Key_Right)
                root.pan(root.start + root.span * (event.key === Qt.Key_Left ? -1 : 1) / 8);
            else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                const m = root.map.currentMeasure;
                const pt = graph.measureGuide(m);
                if (pt.occupied === false) {
                    if (root.playback.playingSong)
                        root.playback.togglePlayback();
                    root.edited(root.map.addPointAt(m, pt.bpm, pt.gradual));
                }
                root.reveal(m);
                root.inspect(root.map.activePointIndex);
            } else if (event.key === Qt.Key_Escape && pointer.mode !== "")
                root.cancel();
            else
                return;
            event.accepted = true;
        }

        Rectangle {
            id: needle

            objectName: "tempoMapNeedle"
            x: {
                if (!root.map.active)
                    return -1;
                const revision = root.map.revision;
                const offset = root.start, span = root.span, w = graph.width;
                return graph.cursorX(root.playback.position);
            }
            y: 15
            visible: x >= 40 && x <= graph.width - 12
            width: 1
            opacity: 0.75
            height: graph.height - 44
            color: Theme.playbackInk
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                width: 6
                height: 6
                rotation: 45
                color: parent.color
            }
        }
        Rectangle {
            visible: pointer.guide !== null && !pointer.guide.occupied
            width: 14
            height: width
            radius: width / 2
            x: (pointer.guide?.x ?? 0) - radius
            y: (pointer.guide?.y ?? 0) - radius
            color: Theme.accent
            opacity: pointer.guide?.snapped ? 1 : 0.7
            Label {
                anchors.centerIn: parent
                color: Theme.surface
                text: "+"
            }
        }
        Rectangle {
            visible: pointer.ruler && !pointer.pressed
            x: pointer.mouseX
            y: 27
            width: 1
            height: graph.height - 57
            color: Theme.inkSoft
        }
        MouseArea {
            id: pointer

            objectName: "tempoMapGraphMouseArea"
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            property var guide: null
            property string mode: ""
            property int row: -1
            property real origin: 0
            property real downX: 0
            property real downY: 0
            readonly property bool ruler: containsMouse && mouseY >= height - 30 && mouseX >= 30

            // The point held may be gone, and its row another's.
            Connections {
                target: root.map

                function onMapChanged() {
                    if (pointer.mode === "point")
                        pointer.mode = "";
                }
            }
            cursorShape: mode === "pan" || graph.previewActive ? Qt.ClosedHandCursor
                         : ruler ? Qt.PointingHandCursor : row >= 0 ? Qt.OpenHandCursor : Qt.CrossCursor
            onExited: {
                guide = null;
                if (!pressed)
                    row = -1;
            }
            onCanceled: root.cancel()
            onPressed: mouse => {
                graph.forceActiveFocus(Qt.MouseFocusReason);
                guide = null;
                origin = root.start;
                downX = mouse.x;
                downY = mouse.y;
                row = graph.pointIndexAt(mouse.x, mouse.y);
                if (mouse.y >= height - 30 && mouse.x >= 30) {
                    origin = root.playback.position;
                    mode = "seek";
                    root.seek(mouse.x, true);
                } else if (row >= 0) {
                    if ((mouse.modifiers & Qt.AltModifier) && row > 0) {
                        root.edited(root.map.removePoint(row));
                        return;
                    }
                    mode = "point";
                } else if (mouse.x >= 40 && mouse.x <= width - 12 && mouse.y >= 27 && mouse.y < height - 30)
                    mode = "insert";
            }
            onPositionChanged: mouse => {
                if (!pressed) {
                    row = graph.pointIndexAt(mouse.x, mouse.y);
                    guide = row < 0 && mouse.x >= 40 && mouse.x <= width - 12
                            && mouse.y >= 27 && mouse.y < height - 30 ? graph.guideAt(mouse.x, mouse.y) : null;
                    return;
                }
                if (mode === "seek") {
                    if (Math.abs(mouse.x - downX) >= 3)
                        root.seek(mouse.x, false);
                    return;
                }
                if (mode !== "pan" && !graph.previewActive && Math.hypot(mouse.x - downX, mouse.y - downY) < 4)
                    return;
                if (mode === "point") {
                    if (!graph.previewActive) {
                        if (root.playback.playingSong)
                            root.playback.togglePlayback();
                        graph.beginDrag(row, downX);
                    }
                    graph.updateDrag(mouse.x, mouse.y);
                } else if (mode === "insert" || mode === "pan") {
                    mode = "pan";
                    root.pan(origin - (mouse.x - downX) * root.span / root.plotWidth);
                }
            }
            onReleased: mouse => {
                if (graph.previewActive)
                    root.edited(graph.commitDrag());
                else if (mode === "insert")
                    root.place(downX, downY);
                mode = "";
                row = -1;
                guide = null;
            }
            onDoubleClicked: mouse => {
                if (ruler)
                    root.fit();
            }
            onWheel: wheel => {
                if (pressed)
                    return;
                guide = null;
                const delta = wheel.angleDelta;
                if ((wheel.modifiers & Qt.ShiftModifier) || Math.abs(delta.x) > Math.abs(delta.y))
                    root.pan(root.start - (delta.x || delta.y) * root.span / 720);
                else
                    root.zoom(Math.pow(2, delta.y / 240), Math.max(0, Math.min(1, (wheel.x - 40) / root.plotWidth)));
            }
        }
        IconButton {
            objectName: "tempoMapFit"
            anchors.right: parent.right
            visible: root.zoomed
            iconPath: Icons.expandWidth
            tip: qsTr("Show entire song")
            onClicked: root.fit()
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: badgeTimer.running
            padding: 4
            text: Math.round(100 / root.span) / 100 + "×"
            color: Theme.pearl
            background: Rectangle { color: Theme.night; radius: Theme.radiusSmall }
            Timer { id: badgeTimer; interval: 950 }
        }
    }
    TempoMapGraph {
        id: overview

        objectName: "tempoOverview"
        activeFocusOnTab: true
        Keys.forwardTo: [graph]
        visible: root.zoomed
        Layout.fillWidth: true
        Layout.preferredHeight: 24
        miniature: true
        model: visible ? root.map : null
        areaColor: Theme.accentWash
        lineColor: Theme.inkSoft
        Rectangle {
            x: root.start * parent.width
            width: root.span * parent.width
            height: parent.height
            radius: Theme.radiusSmall
            border.color: Theme.accent
            color: Theme.accentWash
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            property real offset
            onPressed: mouse => {
                const dx = mouse.x / width - root.start;
                offset = dx >= 0 && dx <= root.span ? dx : root.span / 2;
                root.pan(mouse.x / width - offset);
            }
            onPositionChanged: mouse => {
                if (pressed)
                    root.pan(mouse.x / width - offset);
            }
        }
    }
}
