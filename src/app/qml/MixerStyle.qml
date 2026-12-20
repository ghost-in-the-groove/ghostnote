// SPDX-License-Identifier: AGPL-3.0-or-later
pragma Singleton
import QtQuick
import QtCore

QtObject {
    id: root

    property int dial: 0
    property int meter: 0
    property bool stereo: true
    property int handleStyle: 0
    property bool filled: true
    property int strength: 100
    property bool showPanValue: true
    property bool ticks: false
    property bool snap: true
    property int sensitivity: 1

    readonly property list<string> dials: [qsTr("Arc"), qsTr("Disc"), qsTr("Dots"), qsTr("Horizontal"), qsTr("Minimal"), qsTr("Studio")]
    readonly property list<string> meters: [qsTr("Simple"), qsTr("LED"), qsTr("Gradient"), qsTr("Zones")]
    readonly property list<string> handles: [qsTr("Line"), qsTr("Fader"), qsTr("Marks"), qsTr("Separate")]
    readonly property list<string> channels: [qsTr("Mono"), qsTr("Stereo")]

    function abbreviate(name: string): string {
        if (name.length <= 8)
            return name;
        const words = name.trim().split(/\s+/);
        const first = Array.from(words[0]).slice(0, words.length > 1 ? 3 : 6).join("");
        return first + "." + (words.length > 1 ? " " + Array.from(words[words.length - 1]).slice(0, 2).join("") + "." : "");
    }

    // Only the normal application window reads and writes user settings.
    property bool remember: false
    readonly property Loader store: Loader {
        active: root.remember
        sourceComponent: Settings {
            category: "TrackMixer"
            property int dial: 0
            property int meter: 0
            property bool stereo: true
            property int handleStyle: 0
            property bool filled: true
            property int strength: 100
            property bool showPanValue: true
            property bool ticks: false
            property bool snap: true
            property int sensitivity: 1
        }
        onLoaded: {
            root.dial = Math.max(0, Math.min(5, item.dial));
            root.meter = Math.max(0, Math.min(3, item.meter));
            root.stereo = item.stereo;
            root.handleStyle = Math.max(0, Math.min(3, item.handleStyle));
            root.filled = item.filled;
            root.strength = Math.max(30, Math.min(100, item.strength));
            root.showPanValue = item.showPanValue;
            root.ticks = item.ticks;
            root.snap = item.snap;
            root.sensitivity = Math.max(0, Math.min(2, item.sensitivity));
        }
    }

    onDialChanged: { if (store.item) store.item.dial = dial; }
    onMeterChanged: { if (store.item) store.item.meter = meter; }
    onStereoChanged: { if (store.item) store.item.stereo = stereo; }
    onHandleStyleChanged: { if (store.item) store.item.handleStyle = handleStyle; }
    onFilledChanged: { if (store.item) store.item.filled = filled; }
    onStrengthChanged: { if (store.item) store.item.strength = strength; }
    onShowPanValueChanged: { if (store.item) store.item.showPanValue = showPanValue; }
    onTicksChanged: { if (store.item) store.item.ticks = ticks; }
    onSnapChanged: { if (store.item) store.item.snap = snap; }
    onSensitivityChanged: { if (store.item) store.item.sensitivity = sensitivity; }

    function reset() {
        resetVolume();
        resetPan();
    }

    function resetVolume() {
        meter = 0;
        stereo = true;
        handleStyle = 0;
        filled = true;
        strength = 100;
    }

    function resetPan() {
        dial = 0;
        showPanValue = true;
        ticks = false;
        snap = true;
        sensitivity = 1;
    }
}
