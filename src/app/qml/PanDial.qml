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
    property bool showTicks: MixerStyle.ticks
    property bool snapToCentre: MixerStyle.snap
    property int dragSensitivity: MixerStyle.sensitivity
    property int design: MixerStyle.dial
    property bool example: false
    /// As TrackMeterFader's: a click is clicked() and the wheel is the list's.
    property bool gentle: false
    readonly property bool linearDial: design === 3
    /// Under it for the keyboard (`under`), at the pointer for the mouse.
    function openMenu(under = false) {
        if (example)
            return;
        const opened = menu.createObject(root, { dial: true });
        if (under)
            opened.popup(root, 0, root.height);
        else
            opened.popup();
    }
    Accessible.ignored: example && !enabled
    Keys.onPressed: event => {
        if (!example && event.key === Qt.Key_Menu) {
            root.openMenu(true);
            event.accepted = true;
        }
    }
    TapHandler {
        enabled: !root.example && !root.gentle
        acceptedButtons: Qt.RightButton
        onTapped: root.openMenu()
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
    signal clicked()

    onMoved: preview(value)
    onReleased: commit(value)

    background: Item {
        anchors.fill: parent

        Item {
            visible: root.linearDial
            width: parent.width - 8
            x: 4
            height: parent.height
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                height: 3
                radius: 1.5
                color: Theme.gauge
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: Math.min(0.5, root.position) * parent.width
                width: Math.abs(root.position - 0.5) * parent.width
                height: 3
                color: root.tint
            }
            Repeater {
                model: root.linearDial && root.showTicks ? 5 : 0
                Rectangle {
                    required property int index
                    x: parent.width * index / 4
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: 7
                    color: Theme.inkSoft
                }
            }
            Rectangle {
                anchors.centerIn: parent
                height: 9
                width: 1
                color: Theme.ink
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: root.position * parent.width - width / 2
                width: 6
                height: 14
                radius: 2
                color: root.tint
                border.color: root.visualFocus ? root.tint : Theme.bar
            }
        }
        Repeater {
            model: !root.linearDial && root.showTicks ? 9 : 0
            Item {
                required property int index
                anchors.fill: parent
                rotation: (index - 4) * 33.75
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: 2
                    color: Theme.inkSoft
                }
            }
        }
        Repeater {
            model: root.design === 2 ? 21 : 0
            Rectangle {
                required property int index
                readonly property real angle: (index - 10) * 13.5
                width: root.width * 0.066
                height: width
                radius: width / 2
                x: (root.width - width) / 2 + root.width * 0.37 * Math.sin(angle * Math.PI / 180)
                y: (root.height - height) / 2 - root.height * 0.37 * Math.cos(angle * Math.PI / 180)
                color: angle >= Math.min(0, root.turn) - 6 && angle <= Math.max(0, root.turn) + 6
                       ? root.tint : Theme.gauge
            }
        }
        Shape {
            visible: !root.linearDial && root.design !== 2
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
                    radiusX: root.width * 0.365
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
                    radiusX: root.width * 0.365
                    radiusY: radiusX
                    startAngle: -90
                    sweepAngle: root.turn
                }
            }
        }
        Rectangle {
            visible: !root.linearDial
            anchors.horizontalCenter: parent.horizontalCenter
            width: 2
            height: 3
            color: Theme.ink
        }
        Rectangle {
            anchors.centerIn: parent
            visible: !root.linearDial
            width: root.width * (root.design === 1 ? 0.64 : 0.58)
            height: width
            radius: width / 2
            color: root.design === 4 || root.design === 2 ? "transparent" : root.design === 1 ? root.tint
                   : root.design === 5 ? Theme.graphite : Theme.pressed
            border.color: root.visualFocus ? root.tint : root.design === 5 ? Theme.gauge : Theme.line
            border.width: root.visualFocus ? 2 : root.design === 4 || root.design === 2 ? 0 : root.design === 5 ? 2 : 1
            rotation: root.turn
            Rectangle {
                visible: root.design === 5
                anchors.fill: parent
                anchors.margins: 2
                radius: width / 2
                color: Theme.graphite
                border.color: Theme.graphiteLight
            }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 1
                width: 2
                height: root.design === 4 || root.design === 2 ? parent.height / 2 - 1 : parent.height * 0.27
                radius: 1
                color: root.design === 5 || root.design === 1 ? Theme.pearl : Theme.ink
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
        property real raw
        property bool moved: false
        preventStealing: root.gentle
        onWheel: wheel => {
            if (wheel.modifiers & Qt.ControlModifier || root.example || root.gentle) {
                wheel.accepted = false;
                return;
            }
            const step = wheel.modifiers & Qt.ShiftModifier ? 5 : 1;
            const delta = Math.sign(wheel.angleDelta.y || wheel.angleDelta.x) * step;
            root.commit(Math.max(-1, Math.min(1, (Math.round(root.value * 100) + delta) / 100)));
        }
        onPressed: mouse => {
            cancelled = false;
            moved = false;
            origin = root.stored;
            shown = origin;
            raw = origin;
            start = mouse.x - (root.linearDial ? 0 : mouse.y);
        }
        onPositionChanged: mouse => {
            if (pressed && !cancelled) {
                const pos = mouse.x - (root.linearDial ? 0 : mouse.y);
                if (root.gentle && !moved && Math.abs(pos - start) < 4)
                    return;
                moved = true;
                const fine = (mouse.modifiers & Qt.ShiftModifier) !== 0;
                const speed = root.dragSensitivity === 0 ? 0.006 : root.dragSensitivity === 2 ? 0.021 : 0.0125;
                raw = Math.max(-1, Math.min(1, raw + (pos - start) * speed * (fine ? 0.2 : 1)));
                start = pos;
                shown = !fine && root.snapToCentre && Math.abs(raw) <= 0.03 ? 0 : raw;
                root.preview(shown);
            }
        }
        onReleased: {
            if (root.gentle && !moved)
                root.clicked();
            else if (!cancelled)
                root.commit(shown);
        }
        onCanceled: {
            if (!cancelled)
                root.preview(origin);
        }
        onDoubleClicked: {
            shown = 0;
            moved = true;
            root.commit(0);
        }
    }

    // The end of the drag then keeps nothing, and playback hears the song's pan.
    HeldDrag {
        held: drag.pressed && !drag.cancelled
        onEscaped: {
            drag.cancelled = true;
            root.preview(drag.origin);
        }
    }
}
