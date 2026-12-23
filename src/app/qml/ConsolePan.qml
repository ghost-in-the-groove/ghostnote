// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import QtQuick.Templates as T
import Ghostnote.App

Item {
    id: root
    required property var strip
    readonly property var desk: strip.desk
    readonly property int channel: strip.channel

    T.Slider {
        id: slider
        objectName: "consolePan" + root.channel
        width: parent.width
        height: parent.height - legend.height
        from: -1
        to: 1
        stepSize: 0.01
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        Accessible.name: root.strip.name + " · " + qsTr("Pan")
        ToolTip.visible: hovered && !pressed
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: qsTr("Double-click to centre · Right-click for automation")
        Binding on value {
            when: !slider.pressed
            value: root.strip.mix.pan ?? 0
            restoreMode: Binding.RestoreNone
        }
        property bool moving: false
        // Held after a double tap centred it, or while the strip came to stand
        // for another channel: letting go keeps nothing.
        property bool stale: false
        onMoved: {
            if (stale)
                return;
            if (pressed) {
                moving = true;
                root.strip.hand.preview("pan", value);
                root.desk.writeControl(root.channel, "pan", value, false);
            } else {
                root.strip.change("pan", value);
            }
        }
        onPressedChanged: {
            if (pressed) {
                stale = false;
            } else if (moving) {
                moving = false;
                root.strip.change("pan", value);
            }
        }
        Connections {
            target: root.strip.hand
            function onRebound() {
                slider.stale = slider.pressed;
                slider.moving = false;
                amount.editing = false;
            }
        }
        Keys.onMenuPressed: root.desk.automate(root.channel, "pan")
        TapHandler {
            onDoubleTapped: {
                slider.stale = slider.pressed;
                slider.moving = false;
                root.strip.change("pan", 0);
            }
        }
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: root.desk.automate(root.channel, "pan")
        }
        background: Rectangle {
            anchors.fill: parent
            radius: 3
            color: Theme.desk
            border.color: slider.visualFocus ? Theme.panInk : Theme.line
            Shape {
                id: field
                anchors.fill: parent
                anchors.margins: 1
                readonly property real mid: width / 2
                readonly property real pos: mid * (1 + slider.value)
                ShapePath {
                    strokeWidth: -1
                    fillColor: Qt.alpha(Theme.inkSoft, 0.22)
                    startX: 0
                    startY: 0
                    PathLine { x: field.mid; y: field.height }
                    PathLine { x: field.width; y: 0 }
                    PathLine { x: field.width; y: field.height }
                    PathLine { x: 0; y: field.height }
                }
                ShapePath {
                    strokeWidth: -1
                    fillColor: Theme.panInk
                    startX: field.mid
                    startY: field.height
                    PathLine { x: field.pos; y: field.height * (1 - Math.abs(slider.value)) }
                    PathLine { x: field.pos; y: field.height }
                }
            }
            Rectangle {
                x: Math.min(field.mid, field.pos) + 1
                y: 1
                width: Math.abs(field.mid - field.pos)
                height: field.height
                color: Qt.alpha(Theme.panInk, 0.27)
            }
            Rectangle { x: field.mid; width: 1; y: 1; height: field.height; color: Theme.gauge }
        }
        handle: Rectangle {
            x: slider.position * (slider.width - width)
            y: 1
            width: 3
            height: slider.height - 2
            radius: 1
            color: Theme.panInk
        }
    }
    Row {
        id: legend
        anchors.bottom: parent.bottom
        width: parent.width
        height: 17
        PlainLabel {
            width: 13
            height: legend.height
            padding: 0
            verticalAlignment: Text.AlignVCenter
            text: qsTr("L")
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
        }
        MixValue {
            id: amount
            width: legend.width - 26
            height: legend.height
            padding: 0
            pan: true
            tint: Theme.panInk
            value: slider.value
            onCommit: v => root.strip.change("pan", v)
            onMenuRequested: root.desk.automate(root.channel, "pan")
        }
        PlainLabel {
            width: 13
            height: legend.height
            padding: 0
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignRight
            text: qsTr("R")
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
        }
    }
}
