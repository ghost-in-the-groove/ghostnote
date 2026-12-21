// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property TunerController tuner
    property int design: 0
    property bool preview: false
    property int current: -1
    property bool tuned: false
    property bool neck: false
    property bool motion: true
    property bool strum: true
    property int speed: 30
    signal picked(int index)
    signal edit(int index)
    signal plucked(int index)

    readonly property int count: tuner.stringNames.length
    readonly property bool bridge: design === 5 || neck
    readonly property int leftCount: {
        const half = Math.ceil(count / 2);
        if (design === 1) return Math.min(count, half + 1);
        if (design === 2) return Math.max(0, Math.floor(count / 2) - 1);
        if (design === 3) return count;
        if (design === 4) return 0;
        return half;
    }
    readonly property int rows: Math.max(leftCount, count - leftCount, 1)
    readonly property bool inlineHead: leftCount === count || leftCount === 0
    readonly property real h: Math.min(height, width * (bridge ? 0.86 : inlineHead ? 1.08 : 0.94))
    readonly property real w: Math.min(width, h * (bridge ? 1.45 : 1.22))
    readonly property real diameter: Math.min(Theme.scaled(54), bridge
                                             ? Math.min(w / Math.max(1, count) - 2, h * 0.19)
                                             : Math.min(w * 0.14, h * 0.526 / rows))
    readonly property real nut: bridge ? h * (preview ? 0.04 : 0.26) : h * 0.785

    function position(i: int): real {
        return (i + 0.5) / Math.max(count, 1);
    }
    function postY(i: int): real {
        if (bridge) return h * (neck ? 0.99 : 0.81);
        const row = i < leftCount ? i : count - i - 1;
        const n = i < leftCount ? leftCount : count - leftCount;
        return h * (0.735 - (row + 0.5) * 0.63 / Math.max(n, 1));
    }
    function postX(i: int): real {
        if (bridge) return w * position(i);
        const outer = inlineHead ? 0.083 - 0.16 * (0.72 - postY(i) / h) : 0.097 + postY(i) / h * 0.017;
        return w * (0.5 + (i < leftCount ? -1 : 1) * outer);
    }
    function nutX(i: int): real {
        return bridge ? postX(i) : w * (0.5 + (position(i) - 0.5) * 0.236);
    }

    Item {
        id: board
        anchors.centerIn: parent
        width: root.w
        height: root.h

        // Paint wood, binding and chrome once per layout or palette change.
        Canvas {
            id: wood
            anchors.fill: parent
            property int layoutId: root.design + (root.neck ? 10 : 0) + 20 * root.count
            property color metal: Theme.pearl
            property color body: Theme.graphite
            property color edge: Theme.night
            onLayoutIdChanged: requestPaint()
            onMetalChanged: requestPaint()
            onBodyChanged: requestPaint()
            onEdgeChanged: requestPaint()
            onPaint: {
                const c = getContext("2d");
                c.reset();
                const w = width, h = height;
                if (w < 1 || h < 1) return;
                const nut = root.nut;
                const middle = w / 2;
                const sign = root.leftCount === 0 ? -1 : 1;
                const half = root.bridge ? w / 2 : w * 0.117;
                const dark = Qt.darker(body, 1.72);
                const light = Qt.lighter(body, 1.15);
                const grain = c.createLinearGradient(0, 0, w, 0);
                for (let k = 0; k <= 64; ++k)
                    grain.addColorStop(k / 64, Qt.lighter(dark, 1.14 + 0.08 * Math.cos(k * 3.7)));
                function chrome(y, radius) {
                    const g = c.createLinearGradient(0, y - radius, 0, y + radius);
                    g.addColorStop(0, light);
                    g.addColorStop(0.27, metal);
                    g.addColorStop(0.52, Qt.darker(metal, 1.32));
                    g.addColorStop(1, dark);
                    return g;
                }
                function disc(x, y, radius, fill, stroke) {
                    c.beginPath();
                    c.arc(x, y, radius, 0, 2 * Math.PI);
                    c.fillStyle = fill;
                    c.fill();
                    c.strokeStyle = stroke;
                    c.stroke();
                }
                c.lineWidth = Math.max(0.5, w / 430);
                c.fillStyle = grain;
                c.fillRect(middle - half, nut, 2 * half, h - nut);
                if (root.bridge) {
                    for (let i = 1; i <= 2; ++i) {
                        const y = nut + (h - nut) * i * 0.32;
                        c.fillStyle = chrome(y, h * 0.012);
                        c.fillRect(0, y - h * 0.012, w, h * 0.024);
                    }
                    disc(middle, nut + (h - nut) * 0.48, h * 0.031, light, edge);
                } else {
                    c.save();
                    c.translate(middle, 0);
                    c.scale(w * sign, h);
                    c.beginPath();
                    c.moveTo(-0.117, 0.79);
                    c.bezierCurveTo(-0.118, 0.70, -0.162, 0.752, -0.166, 0.64);
                    if (root.inlineHead) {
                        c.lineTo(-0.031, 0.101);
                        c.bezierCurveTo(-0.007, -0.034, 0.217, -0.004, 0.147, 0.16);
                        c.bezierCurveTo(0.075, 0.26, 0.11, 0.43, 0.124, 0.64);
                    } else {
                        c.lineTo(-0.185, 0.076);
                        c.bezierCurveTo(-0.19, -0.035, -0.147, 0.069, -0.048, 0.016);
                        c.quadraticCurveTo(0, -0.005, 0.048, 0.016);
                        c.bezierCurveTo(0.147, 0.069, 0.19, -0.035, 0.185, 0.076);
                        c.lineTo(0.166, 0.64);
                    }
                    c.bezierCurveTo(0.16, 0.75, 0.117, 0.71, 0.117, 0.79);
                    c.closePath();
                    c.restore();
                    c.fillStyle = grain;
                    c.fill();
                    c.strokeStyle = Qt.alpha(metal, 0.65);
                    c.stroke();
                }
                c.fillStyle = chrome(nut, h * 0.022);
                c.fillRect(middle - half, nut - h * 0.02, half * 2, h * 0.044);
                for (let i = 0; i < root.count; ++i) {
                    const x = root.postX(i), y = root.postY(i);
                    if (root.preview) {
                        c.beginPath();
                        c.moveTo(x, y);
                        c.lineTo(root.nutX(i), nut);
                        if (!root.bridge) c.lineTo(root.nutX(i), h);
                        c.strokeStyle = metal;
                        c.stroke();
                    }
                    if (root.bridge) {
                        if (!root.neck) {
                            const block = Math.min(w / root.count * 0.89, h * 0.14);
                            c.fillStyle = chrome(y, h * 0.17);
                            c.fillRect(x - block / 2, y - h * 0.04, block, h * 0.21);
                            disc(x, y + h * 0.08, block * 0.24, dark, light);
                        }
                        continue;
                    }
                    const side = i < root.leftCount ? -1 : 1;
                    const r = Math.min(w * 0.034, h * 0.235 / root.rows);
                    const pin = root.inlineHead ? x + side * w * 0.078 : middle + side * w * 0.18;
                    c.fillStyle = chrome(y, r * 0.44);
                    c.fillRect(x, y - r * 0.38, pin - x + side * w * 0.029, r * 0.76);
                    c.beginPath();
                    c.moveTo(pin + side * w * 0.018, y - r * 0.61);
                    c.lineTo(pin + side * w * 0.054, y - r);
                    c.bezierCurveTo(pin + side * w * 0.079, y - r, pin + side * w * 0.079, y + r, pin + side * w * 0.054, y + r);
                    c.lineTo(pin + side * w * 0.018, y + r * 0.61);
                    c.closePath();
                    c.fillStyle = chrome(y - r, r * 2.5);
                    c.fill();
                    c.strokeStyle = Qt.alpha(metal, 0.45);
                    c.stroke();
                    disc(x, y, r, chrome(y, r), edge);
                    disc(x, y, 0.77 * r, dark, metal);
                    disc(x, y, 0.55 * r, chrome(y, 0.5 * r), edge);
                    c.beginPath();
                    c.moveTo(x - r * 0.45, y + r * 0.26);
                    c.lineTo(x + r * 0.45, y - r * 0.26);
                    c.strokeStyle = edge;
                    c.stroke();
                }
            }
        }

        Logo {
            visible: !root.bridge && !root.inlineHead
            named: false
            anchors.horizontalCenter: parent.horizontalCenter
            y: height * 0.38
            height: root.h * 0.085
            width: height * aspect
            color: Theme.pearlSoft
        }

        Repeater {
            id: pegs
            model: root.preview ? 0 : root.count
            Item {
                id: post
                required property int index
                readonly property real px: root.postX(index)
                readonly property real py: root.postY(index)
                readonly property real nx: root.nutX(index)
                readonly property bool onLeft: index < root.leftCount
                readonly property bool activeString: !root.preview && index === root.current
                readonly property string pitch: root.tuner.stringNames[index] ?? ""
                readonly property color tint: root.tuned ? Theme.successInk : Theme.accentInk
                readonly property real dx: nx - px
                readonly property real dy: root.nut - py
                readonly property real length: Math.sqrt(dx * dx + dy * dy)
                readonly property real gauge: Math.max(0.55, (1.8 - root.position(index)) * root.h / 245)

                function sound() {
                    wire.pluck(root.tuner.stringHz(index));
                    root.plucked(index);
                }

                TunerStrings {
                    id: wire
                    x: (post.nx + post.px - width) / 2
                    y: (root.nut + post.py - height) / 2
                    rotation: Math.atan2(post.dy, post.dx) * 180 / Math.PI
                    width: post.length
                    height: Math.max(4, root.h * (root.bridge ? 0.074 : 0.029))
                    thickness: post.gauge + (post.activeString ? 0.8 : 0)
                    ink: post.activeString ? post.tint : Theme.pearlSoft
                    live: post.activeString
                    tuner: root.tuner
                    motion: !root.preview && root.motion
                    speed: root.speed
                }
                Rectangle {
                    visible: !root.bridge
                    x: post.nx - width / 2
                    y: root.nut
                    width: wire.thickness
                    height: root.h - y
                    color: wire.ink
                }
                Rectangle {
                    visible: !root.bridge && post.activeString
                    x: post.px - width / 2
                    y: post.py - width / 2
                    width: Math.min(root.w * 0.074, root.h * 0.51 / root.rows)
                    height: width
                    radius: width / 2
                    color: Qt.alpha(post.tint, 0.2)
                    border.width: 2
                    border.color: post.tint
                }

                AbstractButton {
                    id: key
                    objectName: "tunerPeg" + post.index
                    visible: !root.preview
                    width: Math.max(1, root.diameter)
                    height: width
                    x: {
                        if (root.bridge) return post.px - width / 2;
                        const edge = root.inlineHead ? post.px + (post.onLeft ? -1 : 1) * root.w * 0.164
                                                     : root.w * (post.onLeft ? 0.236 : 0.764);
                        return edge - (post.onLeft ? width : 0);
                    }
                    y: root.bridge ? root.nut * 0.55 - height / 2 : post.py - height / 2
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.name: qsTr("String %1: %2").arg(root.count - post.index).arg(post.pitch)
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: Accessible.name
                    onClicked: {
                        root.picked(post.index);
                        post.sound();
                    }
                    Keys.onMenuPressed: root.edit(post.index)
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        onClicked: root.edit(post.index)
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    background: Rectangle {
                        radius: width / 2
                        color: post.activeString ? Qt.tint(Theme.surface, Qt.alpha(post.tint, 0.15))
                                                : key.hovered ? Theme.hover : Theme.surface
                        border.color: post.activeString || key.visualFocus ? post.tint : Theme.gauge
                        border.width: post.activeString || key.visualFocus ? 2 : 1
                    }
                    contentItem: TunerNote {
                        name: post.pitch.replace(/-?[0-9]+$/, "")
                        octave: post.pitch.replace(/^[^0-9-]+/, "")
                        size: key.width * (name.length > 1 || octave.length > 1 ? 0.416 : 0.481)
                        ink: post.activeString ? post.tint : Theme.ink
                        peg: true
                    }
                    Text {
                        visible: !root.bridge
                        x: post.onLeft ? -width - 5 : key.width + 5
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.count - post.index
                        font.pixelSize: Math.min(Theme.fontSmall, Math.max(8, key.width * 0.316))
                        color: post.activeString ? post.tint : Theme.inkSoft
                    }
                }
            }
        }

        Rectangle {
            visible: !root.bridge
            y: root.nut + root.h * 0.065
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.w * 0.25
            height: root.h - y + 1
            gradient: Gradient {
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 1; color: Theme.bar }
            }
        }

        MouseArea {
            visible: root.bridge && !root.preview
            y: root.nut
            height: parent.height - y
            width: parent.width
            cursorShape: Qt.PointingHandCursor
            property int last: -1

            function pick(px: real) {
                const i = Math.floor(px / width * root.count);
                if (i < 0 || i >= root.count || i === last) return;
                if (last < 0) root.picked(i);
                const step = last < i ? 1 : -1;
                for (let j = last < 0 ? i : last + step; j !== i + step; j += step)
                    pegs.itemAt(j).sound();
                last = i;
            }
            onPressed: mouse => {
                last = -1;
                pick(mouse.x);
            }
            onPositionChanged: mouse => { if (pressed && root.strum) pick(mouse.x); }
        }
    }
}
