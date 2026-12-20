// SPDX-License-Identifier: AGPL-3.0-or-later
// A bipolar arc. The slider keeps the same keyboard and preview/commit
// contract as volume. Drag relative to the starting pan, not the click.
import QtQuick
import QtQuick.Shapes
import QtQuick.Controls
import Ghostnote.App

Fader {
    id: root

    required property real stored
    property int design: MixerStyle.dial
    property bool example: false
    Accessible.ignored: example
    Keys.onPressed: event => {
        if (!example && event.key === Qt.Key_Menu) {
            menu.createObject(root, { dial: true }).popup();
            event.accepted = true;
        }
    }
    TapHandler {
        enabled: !root.example
        acceptedButtons: Qt.RightButton
        onTapped: menu.createObject(root, { dial: true }).popup()
    }
    Component { id: menu; MixerMenu {} }
    function cancelGesture() {
        if (drag.pressed)
            drag.cancelled = true;
    }
    value: drag.pressed && !drag.cancelled ? drag.shown : stored

    from: -1
    to: 1
    stepSize: 0.01
    readonly property real turn: value * 135
    ToolTip.visible: drag.pressed || hovered || visualFocus
    ToolTip.delay: drag.pressed ? 0 : Theme.tipDelay
    signal preview(real pan)
    signal commit(real pan)

    onMoved: preview(value)
    onReleased: commit(value)

    background: Item {
        anchors.fill: parent

        Repeater {
            model: root.design === 2 ? 19 : 0
            Rectangle {
                required property int index
                readonly property real angle: (index - 9) * 15
                width: root.width * 0.075
                height: width
                radius: width / 2
                x: (root.width - width) / 2 + root.width * 0.41 * Math.sin(angle * Math.PI / 180)
                y: (root.height - height) / 2 - root.height * 0.41 * Math.cos(angle * Math.PI / 180)
                color: angle >= Math.min(0, root.turn) - 6 && angle <= Math.max(0, root.turn) + 6
                       ? root.tint : Theme.gauge
            }
        }
        Shape {
            visible: root.design !== 2
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                strokeColor: Theme.gauge
                strokeWidth: 3
                capStyle: ShapePath.RoundCap
                fillColor: "transparent"
                PathAngleArc {
                    centerX: root.width / 2
                    centerY: root.height / 2
                    radiusX: root.width * 0.39
                    radiusY: radiusX
                    startAngle: 135
                    sweepAngle: 270
                }
            }
            ShapePath {
                strokeColor: root.tint
                strokeWidth: 3
                capStyle: ShapePath.RoundCap
                fillColor: "transparent"
                PathAngleArc {
                    centerX: root.width / 2
                    centerY: root.height / 2
                    radiusX: root.width * 0.39
                    radiusY: radiusX
                    startAngle: -90
                    sweepAngle: root.turn
                }
            }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 2
            height: 3
            color: Theme.ink
        }
        Rectangle {
            anchors.centerIn: parent
            width: root.width * (root.design === 1 ? 0.64 : 0.58)
            height: width
            radius: width / 2
            color: root.design === 1 ? root.tint : Theme.pressed
            border.color: root.visualFocus ? Theme.accentInk : Theme.line
            border.width: root.visualFocus ? 2 : 1
            rotation: root.turn
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 2
                width: root.design === 2 ? 4 : 2
                height: root.design === 2 ? width : parent.height * (root.design === 1 ? 0.4 : 0.27)
                radius: width / 2
                color: root.design === 1 ? Theme.desk : root.design === 2 ? root.tint : Theme.ink
            }
        }
    }
    handle: Item {}

    MouseArea {
        id: drag

        anchors.fill: parent
        property real shown: root.stored
        cursorShape: Qt.SizeAllCursor
        property bool cancelled: false
        property real origin
        property real start
        onPressed: mouse => {
            cancelled = false;
            origin = root.stored;
            shown = origin;
            start = mouse.x - mouse.y;
        }
        onPositionChanged: mouse => {
            if (pressed && !cancelled) {
                shown = Math.max(-1, Math.min(1, origin + (mouse.x - mouse.y - start) / 80));
                root.preview(shown);
            }
        }
        onReleased: if (!cancelled) root.commit(shown)
        onCanceled: {
            if (!cancelled)
                root.preview(origin);
        }
        onDoubleClicked: {
            shown = 0;
            root.commit(0);
        }
    }
}
