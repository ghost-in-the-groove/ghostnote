// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

// The same string lies across the meter and between each post and nut.
TunerWire {
    id: root
    required property TunerController tuner
    required property bool live
    property real toneHz: 0
    property bool horizontal: false
    property int speed: 100
    property bool motion: true
    property bool moving: false
    readonly property bool heard: live && tuner.hasReading && tuner.vibration > 0

    function pluck(hz: real) {
        if (visible && motion && hz > 0 && !heard) {
            strike(hz);
            moving = true;
        }
    }

    FrameAnimation {
        running: root.visible && root.tuner.active && root.motion && (root.heard || root.moving || root.toneHz > 0)
        onRunningChanged: {
            if (!running) {
                root.moving = false;
                root.rest();
            }
        }
        onTriggered: root.moving = root.advance(root.heard ? root.tuner : null,
                                                frameTime, root.speed / 100, root.horizontal, root.toneHz)
    }
}
