// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

// The volume of a channel of the console with its level beside it: a fader that
// stands, with its scale and its peak light, or lies down where there is little
// height.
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
    property bool lying: false
    /// Lying, a thin rail of the channel's colour with its level in it, a cap
    /// for the hand and the number after it. For a row of the mixer, not for a
    /// column.
    property bool flat: false
    property int numberWidth: Theme.scaled(38)
    /// How much higher than the bar its number stands, for a bar under a name.
    property int numberLift: 0
    readonly property bool horizontal: lying || flat
    readonly property string words: !isFinite(db) ? "−∞"
        : (Math.abs(db) < 0.05 ? 0 : db).toLocaleString(Qt.locale(), "f", 1).replace("-", "−")
    /// Its number shows only under the hand.
    readonly property bool bare: !flat && strip.tiny

    // An undo while its number is typed changes what the field is over.
    onDbChanged: {
        if (input.visible)
            input.give();
    }

    function commit(v: real) {
        if (bus)
            hand.commit("gain", hand.decibels(channel, v));
        else if (channel === -3 && audio)
            audio.masterVolume = v;
        else
            strip.change("volume", v);
    }

    GestureSlider {
        id: slider
        objectName: "consoleVolume" + root.channel
        y: root.horizontal && !root.bare && !root.flat ? parent.height - height - 8 : 0
        width: parent.width - (root.flat ? root.numberWidth : root.horizontal ? 0 : 22)
        height: root.flat ? parent.height : root.horizontal ? (root.bare ? parent.height - 5 : Theme.scaled(14)) : parent.height - 22
        readonly property bool scaleShown: !root.horizontal && height >= 92 && width >= 50
        readonly property real rail: scaleShown ? Math.round(width * 0.23) : width / 2
        orientation: root.horizontal ? Qt.Horizontal : Qt.Vertical
        from: 0
        to: 1
        stepSize: 0.01
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        Accessible.name: root.desk.nameOf(root.channel) + " · " + (root.bus ? qsTr("Utility gain") : qsTr("Volume"))
        stored: root.level
        document: root.hand.document
        // The master's volume is the device's, outside undo.
        keptLive: root.channel === -3
        resettable: true
        onHeard: at => {
            if (root.channel >= 0) {
                root.hand.preview("volume", at);
                root.desk.writeControl(root.channel, "volume", at, false);
            }
        }
        onKept: at => root.commit(at)
        onDropped: {
            root.hand.cancel();
            root.desk.dropControl();
        }
        onReset: {
            if (root.bus)
                root.hand.commit("gain", 0);
            else
                root.commit(root.unity);
        }
        Connections {
            target: root.hand
            function onRebound() {
                slider.drop();
                input.visible = false;
            }
        }
        background: Item {
            Rectangle {
                visible: root.flat
                anchors.verticalCenter: parent.verticalCenter
                width: slider.visualPosition * (slider.width - 6) + 3
                height: 4
                radius: 2
                color: Qt.alpha(root.strip.hue, slider.hovered || slider.pressed ? 0.65 : 0.45)
            }
            Rectangle {
                visible: root.flat
                x: Math.round(root.unity * (slider.width - 6)) + 3
                y: Math.round(parent.height / 2) + 5
                width: 1
                height: Math.min(3, parent.height - y)
                color: Theme.gauge
            }
            Rectangle {
                visible: !root.flat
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
                    color: Theme.gauge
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
                    color: modelData === 0 ? Theme.ink : root.strip.lit ? Theme.inkSoft : Theme.gauge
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
            width: root.flat ? 6 : root.horizontal ? 7 : 20
            height: root.flat ? Math.min(14, slider.height) : root.horizontal ? Math.min(13, slider.height) : Math.min(24, slider.height / 2)
            x: root.horizontal ? slider.visualPosition * (slider.width - width) : slider.rail - width / 2
            y: (root.horizontal ? 0.5 : slider.visualPosition) * (slider.height - height)
            radius: root.flat ? 2 : 3
            border.width: root.flat && !slider.visualFocus ? 0 : 1
            border.color: slider.visualFocus || slider.pressed ? root.strip.hue : Theme.faint
            gradient: Gradient {
                GradientStop { position: 0; color: Theme.ink }
                GradientStop { position: 0.5; color: root.flat ? Theme.ink : Theme.faint }
                GradientStop { position: 1; color: Theme.inkSoft }
            }
            // What keeps the cap apart from the level under it.
            Rectangle {
                visible: root.flat
                z: -1
                anchors.fill: parent
                anchors.margins: -1
                radius: 3
                color: Qt.alpha(Theme.desk, 0.7)
            }
            Rectangle {
                visible: !root.flat
                anchors.centerIn: parent
                width: root.horizontal ? 1 : parent.width - 2
                height: root.horizontal ? parent.height - 2 : 2
                color: Theme.desk
            }
        }
        HoverHandler { cursorShape: root.horizontal ? Qt.SizeHorCursor : Qt.SizeVerCursor }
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
        color: root.flat ? Qt.alpha(Theme.ink, 0.1) : Theme.desk
        radius: 2
        z: root.flat ? -2 : 0
    }
    TrackPeak {
        id: bars
        rotation: root.horizontal ? 0 : -90
        anchors.centerIn: parent
        z: root.flat ? -1 : 0
        anchors.horizontalCenterOffset: root.flat ? (slider.width - root.width) / 2 : root.horizontal ? 0 : root.width / 2 - 11
        anchors.verticalCenterOffset: root.flat ? 0 : root.horizontal ? (root.height - height) / 2 : -8
        width: root.flat ? slider.width : root.horizontal ? root.width : Math.max(0, slider.height - 6)
        height: root.flat ? 4 : root.horizontal ? (root.bare ? 4 : 6) : 13
        stereo: !root.flat
        hub: root.desk.meters
        point: root.strip.point
        active: root.strip.live && root.visible
        track: root.flat ? "transparent" : Theme.desk
        colour: root.flat ? root.strip.hue : Theme.success
        warning: Theme.solo
        hot: Theme.danger
        marker: Theme.ink
        // The mark at its end is what the keyboard reaches.
        Accessible.ignored: true
    }
    TapHandler {
        parent: bars
        enabled: root.horizontal && !root.flat
        onTapped: bars.clearPeak()
    }
    Rectangle {
        visible: root.horizontal && bars.peak >= 0
        anchors.left: bars.right
        anchors.leftMargin: -2
        anchors.verticalCenter: bars.verticalCenter
        width: 3
        height: root.flat ? 10 : bars.height
        color: Theme.danger
        border.color: activeFocus ? Theme.accentInk : color
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: peakMark.ToolTip.text
        Accessible.onPressAction: bars.clearPeak()
        Keys.onSpacePressed: bars.clearPeak()
        Keys.onReturnPressed: bars.clearPeak()
    }
    Rectangle {
        id: peakMark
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
        // Over the pan while the hand is on the fader, with no height of its own.
        y: root.flat ? (parent.height - height - root.numberLift) / 2 : !root.horizontal ? parent.height - height : root.bare ? -height : 0
        z: root.bare ? 3 : 0
        visible: root.flat ? root.numberWidth > 0 : !root.bare || slider.hovered || slider.pressed || hovered || input.visible
        width: root.flat ? root.numberWidth : parent.width
        height: root.flat ? Math.max(parent.height, Theme.scaled(18)) : root.horizontal ? Theme.scaled(15) : 21
        small: true
        textSize: Theme.fontSmall
        text: root.words + (root.flat || (root.horizontal && root.strip.plan.narrow) ? "" : " dB")
        hint: slider.Accessible.name + " (dB)"
        onClicked: {
            input.ringed = number.visualFocus;
            input.give();
            input.visible = true;
            input.selectWhole();
        }
        Field {
            id: input

            /// Whether its button showed that it had the keyboard.
            property bool ringed: false
            /// What the field was given: leaving it as it was writes nothing.
            property string given

            function give() {
                text = given = isFinite(root.db) ? root.db.toFixed(2) : "-96";
                selectAll();
            }

            objectName: "consoleDecibels" + root.channel
            anchors.fill: parent
            visible: false
            leftPadding: 1
            rightPadding: 1
            horizontalAlignment: TextInput.AlignHCenter
            font.pixelSize: Theme.fontCaption
            Accessible.name: number.hint
            // The keyboard goes back to the fader, not stays in the field hidden.
            function close() {
                const typing = activeFocus;
                visible = false;
                if (typing)
                    slider.forceActiveFocus(ringed ? Qt.TabFocusReason : Qt.OtherFocusReason);
            }
            Keys.onEscapePressed: close()
            onEditingFinished: {
                if (!visible)
                    return;
                const d = Number(text.replace(",", "."));
                close();
                if (text === given || !text.trim().length || !isFinite(d))
                    return;
                if (root.bus)
                    root.hand.commit("gain", d);
                else
                    root.commit(root.hand.position(root.channel, d));
            }
        }
    }
    Rectangle {
        anchors.fill: number
        z: 2
        visible: root.bare && number.visible
        radius: 3
        color: Theme.desk
    }
}
