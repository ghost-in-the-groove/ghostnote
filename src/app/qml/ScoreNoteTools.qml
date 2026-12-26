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
    /// Which notes a drag moves: "chosen", "any" or "never" (ADR-0503).
    property string moves: "chosen"
    /// The other end of the selection, when the press took it by one: the drag
    /// makes it longer or shorter. Empty otherwise.
    property var anchor: ({})
    /// The pointer pressed at `from`, off the notes it would move or with
    /// Shift, went far enough to select: the view takes the drag over.
    /// `onNote` when it was on a note, not chosen first.
    signal selectionStarted(from: point, modifiers: int, onNote: bool)
    /// What a drag did to the song, to say with a way back.
    signal moved(message: string)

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
            const at = Qt.point(start.x / unit, start.y / unit);
            // A copy leaves the note where it is: any may be dragged.
            moving = copying ? ScoreNotePicker.hit(document, pageIndex, at)
                             : moves !== "never" && ScoreNotePicker.drags(document, pageIndex, at, moves === "any");
            // Shift draws a box round notes, from one of them too.
            if (((modifiers & Qt.ShiftModifier) && !copying) || anchor.page !== undefined)
                moving = false;
            if (!moving && !copying) {
                armed = false;
                cancelled = true; // the press ends in no click
                selectionStarted(start, modifiers, !(modifiers & Qt.ShiftModifier) && moves === "chosen"
                                 && ScoreNotePicker.hit(document, pageIndex, at));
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

    /// Lets go of a drag still under way.
    function drop() {
        if (dragging)
            finish(end);
    }

    function finish(at: point): bool {
        if (cancelled)
            return true;
        updatePointer(at);
        const apply = armed && dragging && selecting;
        cancel();
        if (!apply)
            return false;
        const done = plan(true).done ?? "";
        if (done.length > 0)
            moved(done);
        return true;
    }

    Rectangle {
        // On the line or the string where it would go, or with the pointer.
        readonly property point at: root.preview.at ? Qt.point(root.preview.at.x * root.unit, root.preview.at.y * root.unit)
                                                    : root.end

        visible: root.dragging
        x: root.moving ? at.x - width / 2 : Math.min(root.start.x, root.end.x)
        y: root.moving ? at.y - height / 2 : Math.min(root.start.y, root.end.y)
        width: root.moving ? root.unit * 1.8 : Math.abs(root.end.x - root.start.x)
        height: root.moving ? root.unit * 1.35 : Math.abs(root.end.y - root.start.y)
        radius: root.moving ? height / 2 : 2
        color: Qt.alpha(Theme.marks.selection.colour, root.moving ? 0.6 : 0.12)
        border.color: root.preview.invalid ? Theme.pageWarning : Theme.marks.selection.edge
    }
}
