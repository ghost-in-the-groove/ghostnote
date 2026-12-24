// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    // Pointer layer inside the keyboard-accessible score pane (ADR-0235).
    Accessible.ignored: true

    required property ScoreDocument document
    required property int pageIndex
    required property real unit
    required property bool selecting
    /// Whether the notes selected are those of a stretch of beats, which the
    /// view marks as a whole.
    property bool inBeats: false
    /// The pointer pressed at `from`, off the notes or with Shift, went far
    /// enough to select: the view takes the drag over.
    signal selectionStarted(from: point, modifiers: int)

    Repeater {
        model: root.document.hasRollSelection && !root.inBeats && !root.document.busy
               && root.document.selectionRevision >= 0 && root.document.caretRect.width >= 0
               ? ScoreNotePicker.boxes(root.document, root.pageIndex) : []

        Rectangle {
            required property rect modelData

            x: modelData.x * root.unit
            y: modelData.y * root.unit
            width: modelData.width * root.unit
            height: modelData.height * root.unit
            radius: height / 3
            color: Qt.alpha(Theme.marks.selection.colour, 0.4)
            border.color: Theme.marks.selection.edge
            border.width: Math.max(1, 0.13 * root.unit)
        }
    }

    property bool armed: false
    property bool dragging: false
    property bool moving: false
    property point start
    property point end
    property int modifiers: 0
    readonly property bool copying: !!(modifiers & (Qt.ControlModifier | Qt.AltModifier))
    property bool vertical: false
    HoverHandler { enabled: root.dragging && root.copying; cursorShape: Qt.DragCopyCursor }
    property bool cancelled: false
    property var preview: ({})
    property int heard: -1
    signal audition(int key)
    onSelectingChanged: if (!selecting && armed) cancel()
    onDocumentChanged: if (armed) cancel()
    function plan(apply: bool): var {
        const a = Qt.point(start.x / unit, start.y / unit);
        const b = Qt.point(end.x / unit, end.y / unit);
        return moving
                ? ScoreNotePicker.drag(document, pageIndex, a, b, vertical, apply, copying,
                                       !!(modifiers & Qt.ShiftModifier))
                : ScoreNotePicker.copyMeasure(document, pageIndex, a, b, apply);
    }
    Timer {
        id: sample
        interval: 35
        onTriggered: {
            if (!root.dragging)
                return;
            root.preview = root.plan(false);
            if (root.vertical && root.preview.key !== undefined && root.heard !== root.preview.key) {
                root.heard = root.preview.key;
                root.audition(root.heard);
            }
        }
    }
    Loader {
        active: root.dragging && !!root.preview.label
        sourceComponent: ToolTip {
            parent: root
            visible: true
            text: root.preview.label ?? ""
            x: Math.max(0, root.end.x - 24)
            y: Math.max(0, root.end.y - 56)
        }
    }

    function begin(at: point, keys: int, mouse: bool) {
        cancelled = false;
        armed = selecting && mouse;
        dragging = false;
        start = at;
        end = at;
        modifiers = keys;
    }

    function updatePointer(at: point) {
        if (!armed || !selecting)
            return;
        end = at;
        if (!dragging && Math.hypot(end.x - start.x, end.y - start.y) >= Qt.styleHints.startDragDistance) {
            moving = ScoreNotePicker.hit(document, pageIndex, Qt.point(start.x / unit, start.y / unit));
            // Shift draws a box round notes, from one of them too.
            if ((modifiers & Qt.ShiftModifier) && !copying)
                moving = false;
            if (!moving && !copying) {
                armed = false;
                cancelled = true; // the press ends in no click
                selectionStarted(start, modifiers);
                return;
            }
            vertical = Math.abs(end.y - start.y) > Math.abs(end.x - start.x);
            dragging = true;
        }
        if (dragging) {
            if (moving && vertical && !copying)
                end = Qt.point(start.x, at.y);
            if (!sample.running)
                sample.start();
        }
    }

    function cancel() {
        cancelled = armed && dragging;
        sample.stop();
        preview = ({});
        heard = -1;
        armed = false;
        dragging = false;
    }

    function finish(at: point): bool {
        if (cancelled)
            return true;
        updatePointer(at);
        const apply = armed && dragging && selecting;
        cancel();
        if (!apply)
            return false;
        plan(true);
        return true;
    }

    Rectangle {
        visible: root.dragging
        x: root.moving ? root.end.x - width / 2 : Math.min(root.start.x, root.end.x)
        y: root.moving ? root.end.y - height / 2 : Math.min(root.start.y, root.end.y)
        width: root.moving ? root.unit * 1.8 : Math.abs(root.end.x - root.start.x)
        height: root.moving ? root.unit * 1.35 : Math.abs(root.end.y - root.start.y)
        radius: root.moving ? height / 2 : 2
        color: Qt.alpha(Theme.marks.selection.colour, root.moving ? 0.6 : 0.12)
        border.color: root.preview.invalid ? Theme.pageWarning : Theme.marks.selection.edge
    }
}
