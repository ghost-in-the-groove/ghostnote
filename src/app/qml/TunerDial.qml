// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

Item {
    id: root

    property int style: 0
    property bool marks: true
    property bool preview: false
    property bool reading: true
    property bool tuned: false
    property real cents: -12
    /// How far from the note is in tune, green on the scale.
    property real inTuneCents: 5
    property string name: "A"
    property string octave: "2"
    property string frequency
    /// Written where the note goes, while there is none.
    property string waiting
    readonly property real unit: Math.max(1, Math.min(height, width / 2.12))
    readonly property real middle: width / 2
    readonly property real origin: (height - unit) / 2
    readonly property bool ring: style === 2
    readonly property real radius: unit * (ring ? 0.38 : 0.705)
    readonly property real cy: origin + unit * (ring ? 0.54 : 1)
    readonly property real span: ring ? 141 : 74
    readonly property color highlight: tuned ? Theme.successInk : Theme.accentInk
    readonly property real fraction: Math.min(1, Math.max(-1, cents / 50))
    readonly property real labelSize: Math.max(9, Math.min(Theme.fontBody, unit * 0.074))

    function angle(value: real): real {
        return value * span * Math.PI / 180;
    }

    // Only the graduated scale is rasterized. The needle moves separately.
    Canvas {
        id: scaleFace
        anchors.fill: parent
        property color tick: Theme.gauge
        property color centre: Theme.successInk
        property int design: root.style
        property bool numbers: root.marks
        property real tolerance: root.inTuneCents
        onTickChanged: requestPaint()
        onCentreChanged: requestPaint()
        onDesignChanged: requestPaint()
        onNumbersChanged: requestPaint()
        onToleranceChanged: requestPaint()
        // Asked for while hidden, a paint is lost, and nothing else asks again.
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            const c = getContext("2d");
            c.reset();
            const u = root.unit;
            const r = root.radius;
            const x = root.middle;
            const y = root.cy;
            const top = root.origin;
            const half = Math.PI / 2;
            if (design === 3) {
                for (let side of [-1, 1]) {
                    for (let j = 0; j < 17; ++j) {
                        const h = u * (0.08 + j * 0.019);
                        c.fillStyle = tick;
                        c.fillRect(x + side * u * (0.48 + j * 0.026) - u * 0.009,
                                   top + u * 0.54 - h / 2, u * 0.018, h);
                    }
                }
                return;
            }
            const linear = design === 1;
            const a = root.angle(1);
            const step = root.preview ? 5 : 1;
            for (let i = -50; i <= 50; i += step) {
                const f = i / 50;
                const theta = a * f;
                const major = i % 10 === 0;
                const length = u * (i === 0 ? 0.115 : major ? 0.084 : i % 5 === 0 ? 0.061 : 0.042);
                const start = r + u * 0.035;
                c.strokeStyle = Math.abs(i) < tolerance ? centre : tick;
                c.lineWidth = Math.max(0.65, (major ? 0.009 : 0.005) * u);
                c.beginPath();
                if (linear) {
                    const px = x + f * u * 0.82;
                    c.moveTo(px, top + u * 0.34);
                    c.lineTo(px, top + u * 0.34 - length);
                } else {
                    c.moveTo(x + start * Math.sin(theta), y - start * Math.cos(theta));
                    c.lineTo(x + (start + length) * Math.sin(theta), y - (start + length) * Math.cos(theta));
                }
                c.stroke();
            }
            for (let strong of [false, true]) {
                const range = strong ? tolerance / 50 : 1;
                c.beginPath();
                c.strokeStyle = strong ? centre : tick;
                c.lineWidth = strong ? Math.max(1.5, u * 0.013) : 0.85;
                if (linear) {
                    c.moveTo(x - range * u * 0.82, top + u * 0.375);
                    c.lineTo(x + range * u * 0.82, top + u * 0.375);
                } else {
                    c.arc(x, y, r, -half - a * range, -half + a * range);
                }
                c.stroke();
            }
        }
    }

    Repeater {
        model: root.preview || !root.marks || root.style === 3 || root.ring ? 0 : 11
        Text {
            required property int index
            readonly property int value: (index - 5) * 10
            readonly property real a: root.angle(value / 50)
            visible: root.unit > 190 || value % 20 === 0 || Math.abs(value) === 50
            x: root.middle - width / 2 + root.unit * (root.style === 1 ? value / 62 : Math.sin(a) * 0.93)
            y: root.origin - height / 2 + root.unit * (root.style === 1 ? 0.16 : 1 - Math.cos(a) * 0.93)
            text: (value > 0 ? "+" : value < 0 ? "−" : "") + Math.abs(value)
            font.pixelSize: root.labelSize
            font.weight: value === 0 ? Font.Bold : Font.Medium
            color: value === 0 ? Theme.successInk : Theme.inkSoft
        }
    }

    Item {
        visible: root.reading && root.style !== 3
        x: root.middle + (root.style === 1 ? root.fraction * root.unit * 0.82 : 0)
        y: root.style === 1 ? root.origin + root.unit * 0.375 : root.cy
        rotation: root.style === 1 ? 0 : root.fraction * root.span
        Behavior on rotation { SmoothedAnimation { duration: 85; velocity: -1 } }
        Behavior on x { SmoothedAnimation { duration: 85; velocity: -1 } }

        Item {
            y: root.style === 1 ? 0 : -root.radius
            Rectangle {
                x: -width / 2
                y: -height * 0.63
                width: Math.max(2, root.unit * 0.021)
                height: root.unit * (root.ring ? 0.153 : 0.226)
                radius: width / 2
                gradient: Gradient {
                    GradientStop { position: 0; color: Theme.ink }
                    GradientStop { position: 0.55; color: root.highlight }
                    GradientStop { position: 1; color: "transparent" }
                }
            }
            Rectangle {
                anchors.centerIn: parent
                width: Math.max(4, root.unit * 0.065)
                height: width
                radius: width / 2
                color: root.highlight
                border.color: Theme.bar
                border.width: Math.max(1, width * 0.16)
            }
        }
    }

    Repeater {
        model: 2
        Text {
            required property int index
            objectName: index === 0 ? "tunerArrowLeft" : "tunerArrowRight"
            x: root.middle - width / 2 + (index * 2 - 1) * root.unit * (root.ring ? 0.7 : 0.72)
            y: root.origin + root.unit * (root.style === 3 ? 0.85 : root.ring ? 0.54 : 0.94) - height / 2
            text: index === 0 ? "♭" : "♯"
            visible: root.marks
            font.pixelSize: Math.max(5, root.unit * 0.14)
            color: Theme.inkSoft
        }
    }

    Rectangle {
        visible: root.style === 3 && root.reading
        x: root.middle - width / 2 + (root.tuned ? 0 : Math.sign(root.fraction) * root.unit * (0.48 + Math.abs(root.fraction) * 0.416))
        y: root.origin + root.unit * (root.tuned ? 0.18 : 0.54) - height / 2
        width: Math.max(2, root.unit * 0.024)
        height: root.unit * (root.tuned ? 0.07 : 0.08 + Math.abs(root.fraction) * 0.304)
        color: root.highlight
        radius: width / 2
    }

    TunerNote {
        id: note

        objectName: "tunerNoteRow"
        visible: root.name.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.origin + root.unit * (root.ring || root.style === 3 ? 0.51 : 0.66) - height / 2
        name: root.name
        octave: root.octave
        size: root.unit * (root.ring ? 0.28 : 0.428)
        ink: root.tuned ? Theme.successInk : Theme.ink
    }
    PlainLabel {
        objectName: "tunerWaiting"
        visible: !note.visible && text.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: note.verticalCenter
        width: Math.min(implicitWidth, root.unit * (root.ring ? 0.62 : 1.1))
        text: root.waiting
        font.pixelSize: Math.min(Theme.tunerWord, Math.max(Theme.fontBody, root.unit * 0.109))
        font.weight: Font.DemiBold
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }

    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.origin + root.unit * (root.ring ? 0.75 : 0.956) - height / 2
        text: root.frequency
        font.pixelSize: Math.max(9, root.unit * (root.ring ? 0.068 : 0.083))
        color: Theme.inkSoft
    }
}
