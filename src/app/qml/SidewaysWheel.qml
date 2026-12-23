// SPDX-License-Identifier: AGPL-3.0-or-later
// Lets the wheel move a row that only scrolls sideways, as a mouse with one
// wheel cannot otherwise. Put in the row or around it.
import QtQuick

WheelHandler {
    id: root

    required property Flickable view

    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    onWheel: event => {
        const view = root.view;
        const last = Math.max(0, view.contentWidth - view.width);
        // A swipe to a side on a touchpad turns a little up or down as well.
        const turn = event.angleDelta;
        const turned = Math.abs(turn.x) > Math.abs(turn.y) ? turn.x : turn.y;
        view.contentX = view.originX
                        + Math.max(0, Math.min(last, view.contentX - view.originX - turned / 2));
    }
}
