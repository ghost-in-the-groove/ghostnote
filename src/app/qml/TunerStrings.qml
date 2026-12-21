// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

// The same string lies across the meter and between each post and nut.
TunerWire {
    id: root
    required property TunerController tuner
    required property bool live
    property int speed: 30
    property real pluckHz: 0
    property real pluckLevel: 0
    property bool motion: true
    readonly property bool heard: live && tuner.hasReading && tuner.level > 0.025

    function pluck(hz: real) {
        if (motion && hz > 0) {
            pluckHz = hz;
            decay.restart();
        }
    }

    NumberAnimation on pluckLevel {
        id: decay
        running: false
        from: 1
        to: 0
        duration: 1300
        easing.type: Easing.OutQuad
    }

    FrameAnimation {
        running: root.visible && root.tuner.active && root.motion && (root.heard || decay.running)
        onRunningChanged: if (!running) root.rest()
        onTriggered: {
            const mic = root.heard;
            root.advance(mic ? root.tuner : null, mic ? root.tuner.frequency : root.pluckHz,
                         mic ? Math.min(1, root.tuner.level * 1.35) : root.pluckLevel,
                         Math.min(frameTime, 0.05) * root.speed / 100);
        }
    }
}
