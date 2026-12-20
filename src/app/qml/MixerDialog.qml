// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppDialog {
    id: root

    title: qsTr("Mixer appearance")
    implicitWidth: Theme.scaled(400) + 40
    standardButtons: Dialog.Close

    function selectStyles(dial: int, meter: int, stereo: bool) {
        MixerStyle.dial = dial;
        MixerStyle.meter = meter;
        MixerStyle.stereo = stereo;
    }

    function resetStyles() {
        MixerStyle.reset();
    }

    contentItem: Column {
        spacing: 12
        Row {
            spacing: 6
            TextButton {
                text: qsTr("Volume")
                kind: options.dial ? "plain" : "main"
                onClicked: options.dial = false
            }
            TextButton {
                text: qsTr("Pan")
                kind: options.dial ? "main" : "plain"
                onClicked: options.dial = true
            }
        }
        MixerOptions {
            id: options
            dial: false
            width: Theme.scaled(400)
        }
        TextButton {
            text: qsTr("Restore defaults")
            onClicked: root.resetStyles()
        }
    }
}
