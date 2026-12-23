// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppDialog {
    id: root

    property ScoreDocument document: null
    readonly property var mix: document && visible ? document.caretMix : ({})

    title: qsTr("Mixer appearance")
    // Its content, its margins and the room of the scroll bar.
    implicitWidth: Theme.scaled(336) + 52
    standardButtons: Dialog.Ok | Dialog.Cancel
    onAboutToShow: options.begin()
    onOpened: standardButton(Dialog.Ok).text = qsTr("Apply")
    onAccepted: options.apply(true)

    function selectStyles(dial: int, meter: int, stereo: bool) {
        MixerStyle.dial = dial;
        MixerStyle.meter = meter;
        MixerStyle.stereo = stereo;
    }

    function resetStyles() {
        MixerStyle.reset();
    }

    contentItem: Flickable {
        id: page

        implicitHeight: Math.min(content.implicitHeight, Math.max(130, (root.parent?.height ?? 720) - 154))
        contentWidth: width
        contentHeight: content.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}
        FocusFollower {
            view: page
        }

        Column {
            id: content

            width: parent.width - 12
            spacing: 12
            Flow {
                width: parent.width
                spacing: 8
                SegmentedControl {
                    labels: [qsTr("Volume"), qsTr("Pan")]
                    sidePadding: 8
                    currentIndex: options.dial ? 1 : 0
                    onActivated: i => options.dial = i === 1
                }
                TextButton {
                    text: qsTr("Restore defaults")
                    onClicked: options.reset(true)
                }
            }
            MixerOptions {
                id: options
                dial: false
                width: parent.width
                trackName: root.mix.trackName ?? ""
                level: root.mix.volume?.value ?? 0.8
                pan: root.mix.pan?.value ?? 0
                tint: Theme.trackHue(root.mix.track ?? 0)
            }
        }
    }
}
