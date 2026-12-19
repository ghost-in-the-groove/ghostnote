// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

Item {
    id: root

    // Pointer layer inside the keyboard-accessible score pane (ADR-0235).
    Accessible.ignored: true

    required property ScoreDocument document
    required property int pageIndex
    required property real unit
    required property bool selecting
    signal gestureStarted()

    function tap(x: real, y: real, modifiers: int): bool {
        return selecting && ScoreNotePicker.tap(document, pageIndex, Qt.point(x, y), modifiers);
    }

    Repeater {
        model: root.document.hasRollSelection && !root.document.busy
               && root.document.selectionRevision >= 0
               ? ScoreNotePicker.boxes(root.document, root.pageIndex) : []

        Rectangle {
            required property rect modelData

            x: modelData.x * root.unit
            y: modelData.y * root.unit
            width: modelData.width * root.unit
            height: modelData.height * root.unit
            radius: height / 3
            color: Qt.alpha(Theme.pageAccent, 0.26)
            border.color: Theme.pageAccentInk
        }
    }

    DragHandler {
        id: drag

        // Share the paper with both tap handlers so a press can still
        // open a symbol or position playback until it becomes a drag.
        parent: root.parent

        property bool moving: false
        property point start
        property point end
        property int modifiers: 0

        enabled: root.selecting
        target: null
        // Grips and barline MouseAreas own their press through release.
        grabPermissions: PointerHandler.CanTakeOverFromHandlersOfDifferentType
                         | PointerHandler.ApprovesTakeOverByAnything
        acceptedDevices: PointerDevice.Mouse
        acceptedButtons: Qt.LeftButton
        onCentroidChanged: {
            if (active)
                end = centroid.position;
        }
        onActiveChanged: {
            if (active) {
                start = centroid.pressPosition;
                end = centroid.position;
                modifiers = centroid.modifiers;
                moving = ScoreNotePicker.hit(root.document, root.pageIndex,
                                            Qt.point(start.x / root.unit, start.y / root.unit));
                root.gestureStarted();
            }
        }
        onGrabChanged: (transition, point) => {
            if (transition !== PointerDevice.UngrabExclusive || !enabled)
                return;
            const a = Qt.point(start.x / root.unit, start.y / root.unit);
            const b = Qt.point(end.x / root.unit, end.y / root.unit);
            if (moving) {
                ScoreNotePicker.drop(root.document, root.pageIndex, a, b,
                                     (modifiers & Qt.AltModifier) !== 0);
            } else if (modifiers & Qt.AltModifier) {
                ScoreNotePicker.copyMeasure(root.document, root.pageIndex, a, b);
            } else {
                ScoreNotePicker.marquee(root.document, root.pageIndex,
                                        Qt.rect(a.x, a.y, b.x - a.x, b.y - a.y),
                                        (modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
            }
        }
    }

    Rectangle {
        visible: drag.active
        x: drag.moving ? drag.end.x - width / 2 : Math.min(drag.start.x, drag.end.x)
        y: drag.moving ? drag.end.y - height / 2 : Math.min(drag.start.y, drag.end.y)
        width: drag.moving ? root.unit * 1.8 : Math.abs(drag.end.x - drag.start.x)
        height: drag.moving ? root.unit * 1.35 : Math.abs(drag.end.y - drag.start.y)
        radius: drag.moving ? height / 2 : 2
        color: Qt.alpha(Theme.pageAccent, drag.moving ? 0.6 : 0.12)
        border.color: Theme.pageAccentInk
    }
}
