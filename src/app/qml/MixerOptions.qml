// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Column {
    id: root

    required property bool dial
    property color tint: Theme.accentInk
    spacing: 10
    // Keep the existing LED preference index while presenting the two continuous bars first.
    readonly property list<int> meterOrder: [0, 2, 1, 3]

    component OptionToggle: TextButton {
        width: root.width
        kind: checked ? "main" : "plain"
        Accessible.role: Accessible.CheckBox
        Accessible.checked: checked
    }

    component Choices: Column {
        id: group

        required property string heading
        required property var labels
        required property int current
        property string preview: ""
        signal chosen(int option)

        width: root.width
        spacing: 5
        PlainLabel {
            text: group.heading
            font.weight: Font.DemiBold
            font.pixelSize: Theme.fontSmall
            color: Theme.ink
        }
        Grid {
            columns: group.preview === "dial" ? 3 : group.labels.length
            spacing: 5
            Repeater {
                model: group.labels
                AbstractButton {
                    id: choice

                    required property int index
                    required property string modelData
                    text: modelData
                    width: Math.floor((group.width + 5) / parent.columns) - 5
                    height: Theme.scaled(group.preview ? 62 : 30)
                    checked: group.current === index
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: group.heading + " " + text
                    Accessible.checked: checked
                    onClicked: group.chosen(index)
                    ToolTip.visible: hovered && group.preview === "channels"
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: index === 0
                                  ? qsTr("Show the louder channel. This does not change the sound.")
                                  : qsTr("Show left above right. This does not change the sound.")
                    background: Rectangle {
                        color: choice.checked ? Theme.accentWash : choice.hovered ? Theme.hover : Theme.bar
                        border.color: choice.checked || choice.visualFocus ? Theme.accentInk : Theme.line
                        border.width: choice.visualFocus ? 2 : 1
                        radius: Theme.radiusSmall
                    }
                    contentItem: Column {
                        spacing: 2
                        topPadding: 5
                        // Load only examples, without registering a live audio tap.
                        Loader {
                            visible: !!group.preview
                            anchors.horizontalCenter: parent.horizontalCenter
                            enabled: false
                            width: group.preview === "dial" ? (choice.index === 3 ? 68 : 32) : choice.width - 16
                            height: 32
                            Component.onCompleted: {
                                if (group.preview === "dial")
                                    setSource("PanDial.qml", {stored: 0.35, design: choice.index,
                                        example: true, opacity: 1, tint: root.tint});
                                else if (group.preview)
                                    setSource("TrackMeterFader.qml", {
                                        hub: null, point: "", stored: 0.62, example: true,
                                        active: false, tint: root.tint, showReset: false,
                                        design: group.preview === "meter" ? root.meterOrder[choice.index] : 0,
                                        stereo: group.preview === "channels" && choice.index === 1,
                                        handleStyle: group.preview === "handle" ? choice.index : -1
                                    });
                            }
                        }
                        PlainLabel {
                            width: choice.width - 4
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: choice.text
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: Theme.fontSmall
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: 9
                            color: choice.checked ? Theme.accentInk : Theme.ink
                        }
                    }
                }
            }
        }
    }

    Loader {
        width: parent.width
        active: root.visible
        sourceComponent: root.dial ? panControls : volumeControls
    }
    Component {
        id: volumeControls
        Column {
            spacing: 10
            Choices {
                heading: qsTr("Signal meter")
                preview: "meter"
                labels: root.meterOrder.map(i => MixerStyle.meters[i])
                current: root.meterOrder.indexOf(MixerStyle.meter)
                onChosen: option => MixerStyle.meter = root.meterOrder[option]
            }
            Choices {
                heading: qsTr("Meter display")
                preview: "channels"
                labels: MixerStyle.channels
                current: Number(MixerStyle.stereo)
                onChosen: option => MixerStyle.stereo = option === 1
            }
            Choices {
                heading: qsTr("Volume control")
                preview: "handle"
                labels: MixerStyle.handles
                current: MixerStyle.handleStyle
                onChosen: option => MixerStyle.handleStyle = option
            }
            Choices {
                visible: MixerStyle.handleStyle < 2
                heading: qsTr("Finish")
                labels: [qsTr("Hollow"), qsTr("Filled")]
                current: Number(MixerStyle.filled)
                onChosen: option => MixerStyle.filled = option === 1
            }
            Row {
                visible: MixerStyle.handleStyle < 2 && MixerStyle.filled
                spacing: 8
                PlainLabel {
                    id: opacityLabel
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Opacity")
                    color: Theme.inkSoft
                }
                Fader {
                    objectName: "handleOpacity"
                    width: root.width - opacityLabel.width - 70
                    from: 30
                    to: 100
                    stepSize: 5
                    snapMode: Slider.SnapAlways
                    value: MixerStyle.strength
                    tip: opacityLabel.text
                    onMoved: MixerStyle.strength = Math.round(value)
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%1 %").arg(MixerStyle.strength)
                    color: Theme.ink
                }
            }
        }
    }
    Component {
        id: panControls
        Column {
            spacing: 10
            Choices {
                heading: qsTr("Design")
                preview: "dial"
                labels: MixerStyle.dials
                current: MixerStyle.dial
                onChosen: option => MixerStyle.dial = option
            }
            Choices {
                heading: qsTr("Sensitivity")
                labels: [qsTr("Slow"), qsTr("Normal"), qsTr("Fast")]
                current: MixerStyle.sensitivity
                onChosen: option => MixerStyle.sensitivity = option
            }
            OptionToggle {
                text: qsTr("Show value")
                checked: MixerStyle.showPanValue
                onClicked: MixerStyle.showPanValue = !checked
            }
            OptionToggle {
                text: qsTr("Reference marks")
                checked: MixerStyle.ticks
                onClicked: MixerStyle.ticks = !checked
            }
            OptionToggle {
                text: qsTr("Snap to centre")
                checked: MixerStyle.snap
                onClicked: MixerStyle.snap = !checked
            }
            PlainLabel {
                text: qsTr("Shift-drag for fine adjustment · Double-click to centre")
                color: Theme.inkSoft
                width: root.width
                wrapMode: Text.WordWrap
                font.pixelSize: Theme.fontCaption
            }
        }
    }
}
