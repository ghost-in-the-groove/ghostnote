// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Column {
    id: root

    objectName: "mixerStyleOptions"
    required property bool dial
    property color tint: Theme.accentInk
    spacing: 10
    // Keep the existing LED preference index while presenting the two continuous bars first.
    readonly property list<int> meterOrder: [0, 2, 1, 3]

    property string trackName
    property real level: 0.8
    property real pan: 0
    property int meter
    property int handleStyle
    property bool stereo
    property bool filled
    property int strength
    property int design
    property bool showPanValue
    property bool ticks
    property bool snap
    property int sensitivity
    property string hovering
    property int hoverIndex

    // Only Apply writes to MixerStyle (and the user's preferences). Dragging
    // the example never changes the track, even after Apply.
    function begin() {
        meter = MixerStyle.meter;
        handleStyle = MixerStyle.handleStyle;
        stereo = MixerStyle.stereo;
        filled = MixerStyle.filled;
        strength = MixerStyle.strength;
        design = MixerStyle.dial;
        showPanValue = MixerStyle.showPanValue;
        ticks = MixerStyle.ticks;
        snap = MixerStyle.snap;
        sensitivity = MixerStyle.sensitivity;
        hovering = "";
    }

    function apply(both: bool) {
        if (both || !dial) {
            MixerStyle.meter = meter;
            MixerStyle.handleStyle = handleStyle;
            MixerStyle.stereo = stereo;
            MixerStyle.filled = filled;
            MixerStyle.strength = strength;
        }
        if (both || dial) {
            MixerStyle.dial = design;
            MixerStyle.showPanValue = showPanValue;
            MixerStyle.ticks = ticks;
            MixerStyle.snap = snap;
            MixerStyle.sensitivity = sensitivity;
        }
    }

    function reset(both: bool) {
        if (both || !dial) {
            meter = 0;
            handleStyle = 0;
            stereo = true;
            filled = true;
            strength = 100;
        }
        if (both || dial) {
            design = 0;
            showPanValue = true;
            ticks = false;
            snap = true;
            sensitivity = 1;
        }
    }

    onDialChanged: hovering = ""

    Loader {
        active: root.visible
        width: root.width
        sourceComponent: Rectangle {
            objectName: "mixerStylePreview"
            color: Theme.bar
            radius: Theme.radiusSmall
            implicitHeight: Theme.scaled(62)
            border.color: Theme.line

            RowLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8

                PlainLabel {
                    visible: root.trackName.length > 0
                    Layout.maximumWidth: root.width * 0.27
                    text: root.trackName
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideRight
                    color: Theme.ink
                }
                // Load by URL as both controls can themselves open this menu.
                Loader {
                    id: meterExample

                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(36)
                    Component.onCompleted: setSource("TrackMeterFader.qml", {
                        objectName: "styleMeter", hub: null, point: "", stored: root.level,
                        example: true, active: false,
                        showReset: false, tint: root.tint, popupObjectName: "sampleVolumeEntry",
                        percentObjectName: "sampleVolumePercent", tip: qsTr("Volume")
                    })
                    onLoaded: {
                        // The track becomes available when the dialog opens.
                        // A gesture replaces only this local binding.
                        item.stored = Qt.binding(() => root.level);
                        item.tint = Qt.binding(() => root.tint);
                        item.design = Qt.binding(() => root.hovering === "meter"
                                                  ? root.meterOrder[root.hoverIndex] : root.meter);
                        item.handleStyle = Qt.binding(() => root.hovering === "handle"
                                                       ? root.hoverIndex : root.handleStyle);
                        item.stereo = Qt.binding(() => root.stereo);
                        item.handleFilled = Qt.binding(() => root.filled);
                        item.handleStrength = Qt.binding(() => root.strength);
                        item.commit.connect(amount => meterExample.item.stored = amount);
                    }
                }
                PlainLabel {
                    Layout.preferredWidth: Theme.scaled(43)
                    text: qsTr("%1 %").arg(Math.round((meterExample.item?.value ?? root.level) * 100))
                    horizontalAlignment: Text.AlignRight
                    color: Theme.ink
                    font.pixelSize: Theme.fontSmall
                }
                Loader {
                    id: panExample

                    Layout.preferredWidth: Theme.scaled(item?.linearDial ? 66 : 38)
                    Layout.preferredHeight: Theme.scaled(38)
                    Component.onCompleted: setSource("PanDial.qml", {
                        objectName: "stylePan", stored: root.pan, example: true,
                        tint: root.tint, tip: qsTr("Pan")
                    })
                    onLoaded: {
                        item.stored = Qt.binding(() => root.pan);
                        item.tint = Qt.binding(() => root.tint);
                        item.design = Qt.binding(() => root.hovering === "dial" ? root.hoverIndex : root.design);
                        item.showTicks = Qt.binding(() => root.ticks);
                        item.snapToCentre = Qt.binding(() => root.snap);
                        item.dragSensitivity = Qt.binding(() => root.sensitivity);
                        item.commit.connect(amount => panExample.item.stored = amount);
                    }
                }
                PlainLabel {
                    readonly property int amount: Math.round((panExample.item?.value ?? root.pan) * 100)
                    visible: root.showPanValue
                    Layout.preferredWidth: Theme.scaled(40)
                    text: amount === 0 ? qsTr("C", "centre")
                          : amount < 0 ? qsTr("%1 L").arg(-amount) : qsTr("%1 R").arg(amount)
                    color: Theme.ink
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }

    component OptionToggle: AbstractButton {
        id: toggle

        width: root.width
        height: Theme.control
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.CheckBox
        Accessible.name: text
        Accessible.checked: checked
        background: Rectangle {
            radius: Theme.radiusSmall
            color: toggle.hovered ? Theme.hover : "transparent"
            border.width: toggle.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: PlainLabel {
            leftPadding: 5
            text: toggle.text
            color: Theme.ink
            verticalAlignment: Text.AlignVCenter
            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: 5
                anchors.verticalCenter: parent.verticalCenter
                radius: 9
                width: 32
                height: 18
                color: toggle.checked ? Theme.accentInk : Theme.faint
                Rectangle {
                    width: 14
                    height: width
                    radius: width / 2
                    color: Theme.surface
                    x: toggle.checked ? 16 : 2
                    y: 2
                }
            }
        }
    }

    component Setting: RowLayout {
        id: setting

        required property string heading
        required property var labels
        required property int current
        property list<string> hints
        signal chosen(int option)

        width: root.width
        PlainLabel {
            Layout.fillWidth: true
            text: setting.heading
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            wrapMode: Text.Wrap
        }
        SegmentedControl {
            labels: setting.labels
            hints: setting.hints
            sidePadding: 8
            currentIndex: setting.current
            onActivated: option => setting.chosen(option)
        }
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
                    height: Math.max(52, Theme.scaled(58))
                    checked: group.current === index
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: group.heading + " " + text
                    Accessible.checked: checked
                    onClicked: group.chosen(index)
                    onHoveredChanged: updateChoice()
                    onVisualFocusChanged: updateChoice()
                    function updateChoice() {
                        if (hovered || visualFocus) {
                            root.hovering = "";
                            root.hoverIndex = index;
                            root.hovering = group.preview;
                        } else if (root.hovering === group.preview && root.hoverIndex === index) {
                            root.hovering = "";
                        }
                    }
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
                            width: group.preview === "dial" ? (choice.index === 3 ? choice.width - 16 : height)
                                                            : choice.width - 16
                            height: Theme.scaled(32)
                            Component.onCompleted: {
                                if (group.preview === "dial")
                                    setSource("PanDial.qml", {stored: 0.35, design: choice.index,
                                        example: true, opacity: 1, tint: root.tint});
                                else if (group.preview)
                                    setSource("TrackMeterFader.qml", {
                                        hub: null, point: "", stored: 0.62, example: true,
                                        active: false, tint: root.tint, showReset: false,
                                        design: group.preview === "meter" ? root.meterOrder[choice.index] : 0,
                                        stereo: false,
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
                current: root.meterOrder.indexOf(root.meter)
                onChosen: option => root.meter = root.meterOrder[option]
            }
            Setting {
                heading: qsTr("Meter display")
                hints: [qsTr("Show the louder channel. This does not change the sound."),
                        qsTr("Show left above right. This does not change the sound.")]
                labels: MixerStyle.channels
                current: Number(root.stereo)
                onChosen: option => root.stereo = option === 1
            }
            Choices {
                heading: qsTr("Volume control")
                preview: "handle"
                labels: MixerStyle.handles
                current: root.handleStyle
                onChosen: option => root.handleStyle = option
            }
            Setting {
                visible: root.handleStyle < 2
                heading: qsTr("Finish")
                labels: [qsTr("Hollow"), qsTr("Filled")]
                current: Number(root.filled)
                onChosen: option => root.filled = option === 1
            }
            Row {
                visible: root.handleStyle < 2 && root.filled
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
                    value: root.strength
                    tip: opacityLabel.text
                    onMoved: root.strength = Math.round(value)
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%1 %").arg(root.strength)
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
                current: root.design
                onChosen: option => root.design = option
            }
            Setting {
                heading: qsTr("Sensitivity")
                labels: [qsTr("Slow"), qsTr("Normal"), qsTr("Fast")]
                current: root.sensitivity
                onChosen: option => root.sensitivity = option
            }
            OptionToggle {
                text: qsTr("Show value")
                checked: root.showPanValue
                onClicked: root.showPanValue = !checked
            }
            OptionToggle {
                text: qsTr("Reference marks")
                checked: root.ticks
                onClicked: root.ticks = !checked
            }
            OptionToggle {
                text: qsTr("Snap to centre")
                checked: root.snap
                onClicked: root.snap = !checked
            }
        }
    }
}
