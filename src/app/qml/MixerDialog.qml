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

    component Choices: Column {
        id: group

        required property int kind
        required property string heading
        spacing: 6
        PlainLabel {
            text: group.heading
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        Row {
            spacing: 8
            Repeater {
                model: group.kind === 0 ? MixerStyle.dials : group.kind === 1 ? MixerStyle.meters : MixerStyle.channels
                AbstractButton {
                    id: choice

                    required property int index
                    required property string modelData
                    text: modelData
                    hoverEnabled: true
                    width: group.kind === 0 ? Theme.scaled(128) : Theme.scaled(196)
                    height: Theme.scaled(group.kind === 0 ? 88 : 66)
                    checked: index === (group.kind === 0 ? MixerStyle.dial : group.kind === 1 ? MixerStyle.meter
                                                                                           : Number(MixerStyle.stereo))
                    Accessible.name: group.heading + " " + text
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: checked
                    onClicked: root.selectStyles(group.kind === 0 ? index : MixerStyle.dial,
                                                 group.kind === 1 ? index : MixerStyle.meter,
                                                 group.kind === 2 ? index === 1 : MixerStyle.stereo)
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: choice.checked ? Theme.accentWash : choice.hovered ? Theme.hover : Theme.bar
                        border.color: choice.checked || choice.visualFocus ? Theme.accentInk : Theme.line
                        border.width: choice.visualFocus ? 2 : 1
                    }
                    contentItem: Column {
                        spacing: 5
                        topPadding: 8
                        Loader {
                            anchors.horizontalCenter: parent.horizontalCenter
                            enabled: false
                            sourceComponent: group.kind === 0 ? dialSample : meterSample
                            Component {
                                id: dialSample
                                PanDial {
                                    width: 46
                                    height: 46
                                    opacity: 1
                                    stored: 0.55
                                    example: true
                                    design: choice.index
                                    tint: Theme.accentInk
                                }
                            }
                            Component {
                                id: meterSample
                                TrackMeter {
                                    width: choice.width - 30
                                    height: 22
                                    example: true
                                    hub: null
                                    point: ""
                                    design: group.kind === 1 ? choice.index : MixerStyle.meter
                                    stereo: group.kind === 2 ? choice.index === 1 : MixerStyle.stereo
                                }
                            }
                        }
                        PlainLabel {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: choice.text
                            color: choice.checked ? Theme.accentInk : Theme.ink
                            font.pixelSize: Theme.fontSmall
                        }
                    }
                }
            }
        }
    }

    contentItem: Column {
        spacing: 14
        Choices { kind: 0; heading: qsTr("Pan") }
        Choices { kind: 1; heading: qsTr("Track meter") }
        Choices { kind: 2; heading: qsTr("Channels") }
        TextButton {
            text: qsTr("Restore defaults")
            onClicked: root.resetStyles()
        }
    }
}
