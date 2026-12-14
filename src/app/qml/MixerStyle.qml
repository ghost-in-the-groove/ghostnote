// SPDX-License-Identifier: AGPL-3.0-or-later
pragma Singleton
import QtQuick
import QtCore

QtObject {
    id: root

    property int dial: 0
    property int meter: 0
    property bool stereo: false
    readonly property list<string> dials: [qsTr("Arc"), qsTr("Disc"), qsTr("Dots")]
    readonly property list<string> meters: [qsTr("Continuous bar"), qsTr("Luminous dots")]
    readonly property list<string> channels: [qsTr("Combined"), qsTr("Stereo L/R")]

    // Checks use transient settings. Only a normal window opens the user store.
    property bool remember: false
    readonly property Loader store: Loader {
        active: root.remember
        sourceComponent: Settings {
            category: "TrackMixer"
            property int dial: 0
            property int meter: 0
            property bool stereo: false
        }
        onLoaded: {
            root.dial = Math.max(0, Math.min(2, item.dial));
            root.meter = Math.max(0, Math.min(1, item.meter));
            root.stereo = item.stereo;
        }
    }

    onDialChanged: { if (store.item) store.item.dial = dial; }
    onMeterChanged: { if (store.item) store.item.meter = meter; }
    onStereoChanged: { if (store.item) store.item.stereo = stereo; }

    function reset() {
        dial = 0;
        meter = 0;
        stereo = false;
    }
}
