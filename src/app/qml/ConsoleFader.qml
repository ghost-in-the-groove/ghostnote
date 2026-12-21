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
    // The audio engine squares fader positions, with unity at 80% on
    // tracks and at 100% on master. Utility gain is already in dB.
    readonly property real unity: channel === -3 ? 1 : 0.8
    readonly property real level: bus ? (strip.gain + 48) / 72 : channel === -3
                                  ? audio?.masterVolume ?? 1 : strip.mix.volume ?? unity
    readonly property real db: bus ? slider.value * 72 - 48 : slider.value > 0 ? 40 * Math.log10(slider.value / unity) : -Infinity
    readonly property bool horizontal: strip.tiny || height < 55
    readonly property int inset: strip.tiny && channel >= 0 ? 37 : 0

    function commit(v: real) {
        if (bus)
            desk.backend.setReturnGain(channel, v * 72 - 48);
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
        onMoved: {
            if (!pressed || root.channel === -3) {
                root.commit(value);
            } else {
                pending = value;
                if (root.channel >= 0) {
                    root.desk.editor.document.previewTrackMix(root.channel, value, root.strip.mix.pan);
                    root.desk.writeControl(root.channel, "volume", value, false);
                }
            }
        }
        onPressedChanged: {
            if (!pressed && pending >= 0) {
                root.commit(pending);
                pending = -1;
            }
        }
        background: Item {
            Rectangle {
                anchors.centerIn: parent
                width: root.horizontal ? parent.width : 5
                height: root.horizontal ? 4 : parent.height
                color: Theme.desk
                border.color: Theme.line
                radius: 2
            }
            Repeater {
                model: root.horizontal ? 0 : 9
                Rectangle {
                    required property int index
                    x: parent.width / 2 + 8
                    y: 1 + index * (parent.height - 3) / 8
                    width: index % 2 ? 4 : 9
                    height: 1
                    color: Theme.faint
                }
            }
        }
        handle: Rectangle {
            width: root.horizontal ? 6 : 20
            height: root.horizontal ? Math.min(12, slider.height) : Math.min(24, slider.height / 2)
            x: (root.horizontal ? slider.visualPosition : 0.5) * (slider.width - width)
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
                if (text.trim().length && isFinite(d))
                    root.commit(root.bus ? (d + 48) / 72 : d <= -96 ? 0 : Math.min(1, root.unity * Math.pow(10, d / 40)));
            }
        }
    }
}
