// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App
import QtQuick.Templates as T

Item {
    id: root
    required property var strip
    readonly property var desk: strip.desk
    readonly property int channel: strip.channel
    readonly property bool bus: channel === -1 || channel === -2
    readonly property var audio: desk.meters ? desk.meters.transport : null
    readonly property ChannelMix hand: strip.hand
    /// Where the fader reads 0 dB.
    readonly property real unity: hand.position(channel, 0)
    readonly property real level: bus ? hand.position(channel, strip.gain) : channel === -3
                                  ? audio?.masterVolume ?? unity : strip.mix.volume ?? unity
    readonly property real db: hand.decibels(channel, slider.value)
    readonly property bool horizontal: strip.tiny || height < 55
    readonly property int inset: strip.tiny && channel >= 0 ? 37 : 0

    function commit(v: real) {
        if (bus)
            hand.commit("gain", hand.decibels(channel, v));
        else if (channel === -3 && audio)
            audio.masterVolume = v;
        else
            strip.change("volume", v);
    }

    T.Slider {
        id: slider
        objectName: "consoleVolume" + root.channel
        x: root.horizontal ? root.inset : 0
        y: root.horizontal ? Math.min(15, parent.height * 0.4) : 0
        width: parent.width - (root.horizontal ? x : 22)
        height: root.horizontal ? Math.max(0, parent.height - y - 10) : parent.height - 22
        readonly property bool scaleShown: !root.horizontal && height >= 122 && width >= 50
        readonly property real rail: scaleShown ? Math.round(width * 0.23) : width / 2
        orientation: root.horizontal ? Qt.Horizontal : Qt.Vertical
        from: 0
        to: 1
        stepSize: 0.01
        focusPolicy: Qt.StrongFocus
        Accessible.name: root.desk.nameOf(root.channel) + " · " + (root.bus ? qsTr("Utility gain") : qsTr("Volume"))
        Binding on value {
            when: !slider.pressed
            value: root.level
            restoreMode: Binding.RestoreNone
        }
        property real pending: -1
        // Held after a double tap set 0 dB, or while the strip came to stand
        // for another channel: letting go keeps nothing.
        property bool stale: false
        onMoved: {
            if (stale)
                return;
            if (!pressed || root.channel === -3) {
                root.commit(value);
            } else {
                pending = value;
                if (root.channel >= 0) {
                    root.hand.preview("volume", value);
                    root.desk.writeControl(root.channel, "volume", value, false);
                }
            }
        }
        onPressedChanged: {
            if (pressed) {
                stale = false;
            } else if (pending >= 0) {
                root.commit(pending);
                pending = -1;
            }
        }
        Connections {
            target: root.hand
            function onRebound() {
                slider.stale = slider.pressed;
                slider.pending = -1;
                input.visible = false;
            }
        }
        TapHandler {
            onDoubleTapped: {
                slider.stale = slider.pressed;
                slider.pending = -1;
                if (root.bus)
                    root.hand.commit("gain", 0);
                else
                    root.commit(root.unity);
            }
        }
        background: Item {
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: root.horizontal ? 0 : slider.rail - width / 2
                width: root.horizontal ? parent.width : 5
                height: root.horizontal ? 4 : parent.height
                color: Theme.desk
                border.color: Theme.line
                radius: 2
            }
            Repeater {
                model: root.horizontal || slider.scaleShown ? 0 : 9
                Rectangle {
                    required property int index
                    x: parent.width / 2 + 8
                    y: 1 + index * (parent.height - 3) / 8
                    width: index % 2 ? 4 : 9
                    height: 1
                    color: Theme.faint
                }
            }
            Repeater {
                model: !slider.scaleShown ? [] : root.bus ? [24, 12, 0, -12, -24, -36, -48]
                    : root.channel === -3 ? [0, -6, -12, -24, -48] : [3, 0, -6, -12, -24, -48]
                PlainLabel {
                    required property int modelData
                    readonly property real level: root.hand.position(root.channel, modelData)
                    x: slider.rail + 8
                    width: slider.width - x
                    height: 12
                    y: (slider.height - height) / 2 + (0.5 - level) * (slider.height - slider.handle.height)
                    padding: 0
                    text: (modelData > 0 ? "+" : "") + modelData
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: Math.min(Theme.fontCaption, 10)
                    color: modelData === 0 ? Theme.ink : Theme.inkSoft
                    Rectangle {
                        width: Math.min(7, Math.max(0, parent.width - parent.implicitWidth - 3))
                        height: 1
                        y: parent.height / 2
                        color: parent.color
                    }
                }
            }
        }
        handle: Rectangle {
            width: root.horizontal ? 6 : 20
            height: root.horizontal ? Math.min(12, slider.height) : Math.min(24, slider.height / 2)
            x: root.horizontal ? slider.visualPosition * (slider.width - width) : slider.rail - width / 2
            y: (root.horizontal ? 0.5 : slider.visualPosition) * (slider.height - height)
            radius: 3
            border.color: slider.visualFocus || slider.pressed ? root.strip.hue : Theme.faint
            gradient: Gradient {
                GradientStop { position: 0; color: Theme.ink }
                GradientStop { position: 0.5; color: Theme.faint }
                GradientStop { position: 1; color: Theme.inkSoft }
            }
            Rectangle { anchors.centerIn: parent; width: parent.width - 2; height: 2; color: Theme.desk }
        }
        TapHandler {
            acceptedButtons: Qt.RightButton
            enabled: root.channel >= 0
            onTapped: root.desk.automate(root.channel, "volume")
        }
    }

    Connections {
        target: root.desk
        function onClearPeaks() { bars.clearPeak(); }
    }
    Rectangle {
        anchors.centerIn: bars
        width: root.horizontal ? bars.width : bars.height + 2
        height: root.horizontal ? bars.height : bars.width
        color: Theme.desk
        radius: 2
    }
    TrackPeak {
        id: bars
        rotation: root.horizontal ? 0 : -90
        anchors.centerIn: parent
        anchors.horizontalCenterOffset: root.horizontal ? 0 : root.width / 2 - 11
        anchors.verticalCenterOffset: root.horizontal ? root.height / 2 - 5 : -8
        width: root.horizontal ? root.width : Math.max(0, slider.height - 6)
        height: root.horizontal ? 7 : 13
        stereo: true
        hub: root.desk.meters
        point: root.strip.point
        active: root.strip.live && root.visible
        track: Theme.desk
        colour: Theme.success
        warning: Theme.solo
        hot: Theme.danger
        marker: Theme.ink
    }
    Rectangle {
        anchors.right: parent.right
        width: 20
        height: 5
        visible: !root.horizontal
        radius: 2
        color: bars.peak >= 0 ? Theme.danger : Theme.faint
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: ToolTip.text
        Accessible.onPressAction: bars.clearPeak()
        Keys.onSpacePressed: bars.clearPeak()
        Keys.onReturnPressed: bars.clearPeak()
        border.color: activeFocus ? Theme.accentInk : "transparent"
        border.width: activeFocus ? 2 : 0
        TapHandler { onTapped: bars.clearPeak() }
        HoverHandler { id: peakHover }
        ToolTip.visible: peakHover.hovered
        ToolTip.text: qsTr("Reset peak · %1 dBFS").arg(isFinite(bars.peak) ? bars.peak.toFixed(1) : "−∞")
    }

    ConsoleButton {
        id: number
        anchors.right: parent.right
        y: root.horizontal ? 0 : parent.height - height
        width: parent.width - root.inset
        height: root.horizontal ? 16 : 21
        small: true
        text: (isFinite(root.db) ? root.db.toFixed(root.horizontal ? 0 : 1) : "−∞") + " dB"
        hint: slider.Accessible.name + " (dB)"
        onClicked: {
            input.text = isFinite(root.db) ? root.db.toFixed(2) : "-96";
            input.visible = true;
            input.forceActiveFocus();
            input.selectAll();
        }
        Field {
            id: input
            anchors.fill: parent
            visible: false
            leftPadding: 1
            rightPadding: 1
            horizontalAlignment: TextInput.AlignHCenter
            font.pixelSize: Theme.fontCaption
            Accessible.name: number.hint
            Keys.onEscapePressed: visible = false
            onEditingFinished: {
                if (!visible)
                    return;
                const d = Number(text.replace(",", "."));
                visible = false;
                if (!text.trim().length || !isFinite(d))
                    return;
                if (root.bus)
                    root.hand.commit("gain", d);
                else
                    root.commit(root.hand.position(root.channel, d));
            }
        }
    }
}
