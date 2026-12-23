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
    property real toneHz: 0
    property bool strum: true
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
    // The plate, machines, strings and note targets share the same 440-unit
    // drawing. Extra rows lengthen the plate without stretching the hardware.
    readonly property bool dense: !bridge && rows > 4
    readonly property real plateHeight: Math.max(408, (rows - 1) * 42 + 197)
    readonly property real rowStep: (plateHeight - 197) / Math.max(1, rows - 1)
    readonly property real unit: Math.max(0, Math.min(width / 440, height / plateHeight))
    readonly property real h: bridge ? Math.min(height, width * 0.86) : plateHeight * unit
    readonly property real w: bridge ? Math.min(width, h * 1.45) : 440 * unit
    readonly property real diameter: bridge ? Math.min(Theme.scaled(54), w / Math.max(1, count) - 2, h * 0.19)
                                            : unit * (dense ? 70 : count > 6 ? 56 : 63)
    readonly property real nut: bridge ? h * (preview ? 0.04 : 0.26) : (plateHeight - 88) * unit
    readonly property real keyEdge: (dense ? 108 : 97) * unit

    function pick(i: int) {
        root.picked(i);
        pegs.itemAt(i).sound();
    }
    function position(i: int): real {
        return (i + 0.5) / Math.max(count, 1);
    }
    function row(i: int): int {
        return i < leftCount ? i : count - i - 1;
    }
    function postY(i: int): real {
        if (bridge) return h * (neck ? 0.99 : 0.81);
        const n = i < leftCount ? leftCount : count - leftCount;
        const order = row(i);
        if (dense) return unit * (plateHeight - 133 - rowStep * (order + (rows - n) / 2));
        if (n === 4) return unit * (274 - order * 67);
        if (n === 3) return unit * (264 - order * 86);
        return unit * (n === 2 ? 238 - order * 112 : 184);
    }
    function postX(i: int): real {
        if (bridge) return w * position(i);
        const x = inlineHead ? unit * (174 + row(i) * 80 / Math.max(1, count - 1))
                             : unit * 165 + (postY(i) * 320 / (plateHeight - 88) - 70 * unit) * 0.047;
        return i < leftCount ? x : w - x;
    }
    function nutX(i: int): real {
        if (bridge) return postX(i);
        if (count === 12) return unit * (177 + 16 * Math.floor(i / 2) + (i % 2) * 6);
        return count === 1 ? w / 2 : unit * (180 + 80 * i / (count - 1));
    }

    Item {
        id: board
        anchors.centerIn: parent
        width: root.w
        height: root.h

        // Buttons and shafts sit behind the wood. Their inner ends disappear
        // under the binding as the sides of the plate taper towards the nut.
        Repeater {
            model: root.bridge ? 0 : root.count
            Item {
                id: machine
                required property int index
                readonly property bool mirrored: index >= root.leftCount
                readonly property real reach: Math.abs(x - (mirrored ? root.w - root.keyEdge : root.keyEdge))
                x: root.postX(index)
                y: root.postY(index)

                Rectangle {
                    visible: !root.preview
                    width: Math.max(0, machine.reach - 56 * root.unit)
                    height: Math.max(1, 1.7 * root.unit)
                    x: machine.mirrored ? 56 * root.unit : -machine.reach
                    y: -height / 2
                    color: machine.index === root.current ? (root.tuned ? Theme.successInk : Theme.accentInk)
                                                         : Qt.alpha(Theme.gauge, 0.62)
                }
                Image {
                    source: "../tuner/peg.svg"
                    sourceSize.width: Math.max(1, Math.round(width))
                    width: root.unit * 50
                    height: root.unit * 36
                    mirror: machine.mirrored
                    // The matching note button selects this string from the keyboard.
                    Accessible.ignored: true
                    TapHandler {
                        enabled: !root.preview
                        cursorShape: Qt.PointingHandCursor
                        onTapped: root.pick(machine.index)
                    }
                    x: (machine.mirrored ? 10 : -60) * root.unit
                    y: -height / 2
                }
            }
        }

        Image {
            visible: !root.bridge
            source: root.bridge ? "" : root.inlineHead ? "../tuner/inline.svg" : "../tuner/classic.svg"
            sourceSize.width: Math.max(1, Math.round(width))
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.unit * 184
            height: root.h
            mirror: root.leftCount === 0
        }
        Logo {
            visible: !root.bridge
            named: false
            x: root.unit * (root.inlineHead ? (root.leftCount === 0 ? 148 : 263) : 200)
            y: root.unit * (root.inlineHead ? 16 : 23)
            height: root.unit * (root.inlineHead ? 29 : 38.4)
            width: height * aspect
            color: Theme.pearlSoft
        }
        Image {
            visible: !root.bridge
            source: root.bridge ? "" : "../tuner/nut.svg"
            sourceSize.width: Math.max(1, Math.round(width))
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.nut - root.unit * 0.5
            width: root.unit * 100
            height: root.unit * 16
        }

        Canvas {
            id: fretboard
            visible: root.bridge
            anchors.fill: parent
            property int layoutId: root.design + (root.neck ? 10 : 0) + 20 * root.count
            property color metal: Theme.pearl
            property color body: Theme.graphite
            property color edge: Theme.night
            onLayoutIdChanged: requestPaint()
            onMetalChanged: requestPaint()
            onBodyChanged: requestPaint()
            onEdgeChanged: requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                const c = getContext("2d");
                c.reset();
                const w = width, h = height;
                if (!visible || w < 1 || h < 1) return;
                const nut = root.nut;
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
                c.fillRect(0, nut, w, h - nut);
                for (let i = 1; i <= 2; ++i) {
                    const y = nut + (h - nut) * i * 0.32;
                    c.fillStyle = chrome(y, h * 0.012);
                    c.fillRect(0, y - h * 0.012, w, h * 0.024);
                }
                disc(w / 2, nut + (h - nut) * 0.48, h * 0.031, light, edge);
                c.fillStyle = chrome(nut, h * 0.022);
                c.fillRect(0, nut - h * 0.02, w, h * 0.044);
                if (!root.neck) {
                    for (let i = 0; i < root.count; ++i) {
                        const x = root.postX(i), y = root.postY(i);
                        const block = Math.min(w / root.count * 0.89, h * 0.14);
                        c.fillStyle = chrome(y, h * 0.17);
                        c.fillRect(x - block / 2, y - h * 0.04, block, h * 0.21);
                        disc(x, y + h * 0.08, block * 0.24, dark, light);
                    }
                }
            }
        }

        // The small menu previews need only straight strings.
        Repeater {
            model: root.preview ? root.count : 0
            Item {
                required property int index
                readonly property real dx: root.nutX(index) - x
                readonly property real dy: root.nut - y
                x: root.postX(index)
                y: root.postY(index)
                Rectangle {
                    transformOrigin: Item.Left
                    width: Math.sqrt(parent.dx * parent.dx + parent.dy * parent.dy)
                    height: 0.8
                    rotation: Math.atan2(parent.dy, parent.dx) * 180 / Math.PI
                    color: Theme.pearlSoft
                }
                Rectangle {
                    visible: !root.bridge
                    x: parent.dx
                    y: parent.dy
                    width: 0.8
                    height: root.h - root.nut
                    color: Theme.pearlSoft
                }
            }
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
                readonly property real startX: px + (root.bridge ? 0 : onLeft ? 5 : -5) * root.unit
                readonly property real dx: nx - startX
                readonly property real dy: root.nut - py
                readonly property real length: Math.sqrt(dx * dx + dy * dy)
                readonly property real midi: pitch.length ? 69 + 12 * Math.log2(Math.max(1, root.tuner.stringHz(index)) / root.tuner.a4) : 65
                readonly property real gauge: Math.max(0.7, (1.05 + Math.min(2.4, Math.max(0, (65 - midi) * 0.062))) * root.unit)

                function sound() {
                    wire.pluck(root.tuner.stringHz(index));
                    root.plucked(index);
                }

                TunerStrings {
                    id: wire
                    x: (post.nx + post.startX - width) / 2
                    y: (root.nut + post.py - height) / 2
                    rotation: Math.atan2(post.dy, post.dx) * 180 / Math.PI
                    width: post.length
                    height: root.bridge ? Math.min(root.h * 0.15, root.w * 0.94 / root.count) : Math.max(5, 10 * root.unit)
                    thickness: post.activeString ? Math.max(1.7, 3.3 * root.unit) : post.gauge
                    ink: post.activeString ? post.tint : Theme.pearlSoft
                    toneHz: post.activeString ? root.toneHz : 0
                    live: post.activeString
                    tuner: root.tuner
                    motion: root.motion
                    // Keyboard users pluck the same string with its note button.
                    Accessible.ignored: true
                    TapHandler {
                        enabled: !root.bridge
                        cursorShape: Qt.PointingHandCursor
                        onTapped: root.pick(post.index)
                    }
                }
                Rectangle {
                    visible: !root.bridge
                    x: post.nx - width / 2
                    y: root.nut
                    width: wire.thickness
                    height: root.h - y
                    transformOrigin: Item.Top
                    rotation: -Math.atan2((post.nx - root.w / 2) * 0.06, height) * 180 / Math.PI
                    color: wire.ink
                }
                AbstractButton {
                    id: key
                    objectName: "tunerPeg" + post.index
                    visible: !root.preview
                    width: Math.max(1, root.diameter)
                    height: root.dense ? Math.max(1, Math.min(58, root.rowStep - 4) * root.unit) : width
                    x: root.bridge ? post.px - width / 2
                                   : post.onLeft ? root.keyEdge - width : root.w - root.keyEdge
                    y: root.bridge ? root.nut * 0.55 - height / 2 : post.py - height / 2
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.name: qsTr("String %1: %2").arg(root.count - post.index).arg(post.pitch)
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: Accessible.name
                    onClicked: root.pick(post.index)
                    Keys.onMenuPressed: root.edit(post.index)
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        onClicked: root.edit(post.index)
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    background: Rectangle {
                        radius: root.dense ? Theme.radiusCard : width / 2
                        color: post.activeString ? Qt.tint(Theme.surface, Qt.alpha(post.tint, 0.15))
                                                : key.hovered ? Theme.hover : Theme.surface
                        border.color: post.activeString || key.visualFocus ? post.tint : Theme.gauge
                        border.pixelAligned: false
                        border.width: post.activeString || key.visualFocus ? 2 : 0.8
                    }
                    contentItem: TunerNote {
                        name: post.pitch.replace(/-?[0-9]+$/, "")
                        octave: post.pitch.replace(/^[^0-9-]+/, "")
                        size: Math.min(key.height * 0.58, key.width * (name.length > 1 || octave.length > 1 ? 0.44 : 0.48))
                        ink: post.activeString ? post.tint : Theme.ink
                        peg: true
                    }
                    Text {
                        visible: !root.bridge
                        x: post.onLeft ? (key.width - root.keyEdge - width) / 2
                                       : key.width + (root.keyEdge - key.width - width) / 2
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.count - post.index
                        font.pixelSize: Math.min(Theme.fontBody, Math.max(9, root.w * 0.045))
                        font.weight: post.activeString ? Font.DemiBold : Font.Normal
                        color: post.activeString ? post.tint : Theme.inkSoft
                    }
                }
            }
        }

        Repeater {
            model: root.bridge ? 0 : root.count
            Image {
                id: cap
                // The post extends the hit area of the focusable note button.
                Accessible.ignored: true
                required property int index
                x: root.postX(index) - width / 2
                y: root.postY(index) - height / 2
                width: 38 * root.unit
                height: width
                source: "../tuner/post.svg"
                sourceSize.width: Math.max(1, Math.round(width))

                Rectangle {
                    visible: !root.preview && cap.index === root.current
                    anchors.centerIn: parent
                    width: 32 * root.unit
                    height: width
                    radius: width / 2
                    border.color: root.tuned ? Theme.successInk : Theme.accentInk
                    border.width: Math.max(1, 2.8 * root.unit)
                    color: Qt.alpha(border.color, 0.11)
                }
                TapHandler {
                    enabled: !root.preview
                    cursorShape: Qt.PointingHandCursor
                    onTapped: root.pick(cap.index)
                }
            }
        }

        Rectangle {
            visible: !root.bridge && !root.preview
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
