// SPDX-License-Identifier: AGPL-3.0-or-later
// A power button held down has its effect heard the other way until it is let
// go, to compare (ADR-0484). The song is not touched: a click alone turns it.
import QtQuick
import QtQuick.Templates as T
import Ghostnote.App

Timer {
    id: root

    required property T.AbstractButton button
    /// Where it plays, null with nothing to hear.
    required property MeterHub meters
    /// The channel as the console numbers it, and the effect of it.
    required property int channel
    required property int effectId
    /// It is held now, and the button shows the effect as it is heard.
    property bool comparing: false
    // Let go after a hold: the click that comes with it turns nothing.
    property bool held: false
    readonly property var audio: meters?.transport ?? null

    /// Whether a click is one, and not the end of a hold.
    function clicked(): bool {
        const mere = !held;
        held = false;
        return mere;
    }
    function end() {
        stop();
        if (!comparing)
            return;
        comparing = false;
        audio?.compare(0, 0);
    }

    interval: 380
    onTriggered: {
        if (!audio)
            return;
        comparing = true;
        held = true;
        audio.compare(channel, effectId);
    }
    onEffectIdChanged: end()
    Component.onDestruction: end()
    readonly property Connections hand: Connections {
        target: root.button
        function onPressedChanged() {
            if (root.button.pressed) {
                root.held = false;
                root.restart();
            } else {
                root.end();
            }
        }
    }
}
