// SPDX-License-Identifier: AGPL-3.0-or-later
// A slider whose gesture is one edit: what a drag, a click or a key moves is
// heard as it moves and kept once, when the hand is off. A drag lasts as long
// as the button is held, whatever keys are let go meanwhile; a click is kept
// once it can no longer be the first of a double click; Escape, or an undo or a
// redo asked for under the hand, drops the drag, and the slider shows the song's
// value again while the button is still held.
import QtQuick
import QtQuick.Templates as T
import Ghostnote.App

T.Slider {
    id: root

    /// The value the song holds, shown while no hand is on the slider.
    property real stored: 0
    /// What says historyStepping(), which ends the gesture: a document, or an
    /// editor of one.
    property QtObject document
    /// Each value is kept as the hand gives it.
    property bool keptLive: false
    /// A double click goes back to a default, which reset() asks for.
    property bool resettable: false

    /// The hand is at `at`: what to hear, or to write, before it is kept.
    signal heard(real at)
    signal kept(real at)
    /// Nothing of what was heard is kept.
    signal dropped()
    signal reset()

    // A value moved to and not yet kept.
    property real pending: NaN
    // This press keeps nothing.
    property bool stale: false
    // The value as the press began, for one kept as the hand gives it.
    property real began: 0
    // The press is the button's and has not become a drag.
    property bool clicking: false

    function keep() {
        wait.stop();
        if (isNaN(pending))
            return;
        const at = pending;
        pending = NaN;
        kept(at);
    }

    // Lets go of the gesture, the rest of its press included.
    function drop() {
        wait.stop();
        const heardOf = !isNaN(pending);
        pending = NaN;
        stale = pressed;
        if (heardOf)
            dropped();
    }

    Binding on value {
        when: (!root.pressed || root.stale) && isNaN(root.pending)
        value: root.stored
        restoreMode: Binding.RestoreNone
    }

    onMoved: {
        if (stale) {
            value = stored;
            return;
        }
        if (keptLive) {
            kept(value);
            return;
        }
        pending = value;
        if (pressed)
            heard(value);
        else
            keep();
    }
    onPressedChanged: {
        if (pressed) {
            stale = false;
            began = stored;
            return;
        }
        if (clicking && !isNaN(pending))
            wait.restart();
        else
            keep();
        clicking = false;
    }
    onVisibleChanged: {
        if (!visible && !pressed)
            keep();
    }
    Component.onDestruction: {
        if (wait.running)
            keep();
        else
            drop();
    }

    // The slider would end a press at any key let go, Shift among them: only
    // the button's own release ends the button's press.
    Keys.onReleased: event => event.accepted = pointer.active
    // A click still waiting is kept before a key does anything else.
    Keys.onPressed: {
        if (!root.pressed)
            keep();
    }

    HeldDrag {
        held: root.pressed && !root.stale
        onEscaped: {
            if (root.keptLive)
                root.kept(root.began);
            root.drop();
        }
    }
    PointHandler {
        id: pointer
        onActiveChanged: {
            if (active) {
                wait.stop();
                root.clicking = true;
            }
        }
        onPointChanged: {
            if (active && Math.hypot(point.position.x - point.pressPosition.x,
                                     point.position.y - point.pressPosition.y) >= Qt.styleHints.startDragDistance)
                root.clicking = false;
        }
    }
    TapHandler {
        enabled: root.resettable
        onDoubleTapped: {
            root.drop();
            root.reset();
        }
    }
    Timer {
        id: wait
        interval: Qt.styleHints.mouseDoubleClickInterval
        onTriggered: root.keep()
    }
    Connections {
        target: root.document
        function onHistoryStepping() {
            if (root.pressed)
                root.drop();
            else
                root.keep();
        }
    }
}
