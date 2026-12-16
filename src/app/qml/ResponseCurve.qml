// SPDX-License-Identifier: AGPL-3.0-or-later
// A cabinet response's frequency response (ADR-0441, section 7): its level in
// dB at sixth-octave steps from 62.5 Hz, as the cabinet makes it, on a
// logarithmic frequency axis. The numbers are the processor's own, read on a
// worker; this only draws them.
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    /// The level at each step, in dB.
    property var values: []
    /// The first step's frequency, and the steps' size in octaves.
    property real first: 62.5
    property real step: 1 / 6
    property color tint: Theme.accent
    /// What the picture is, for a screen reader.
    property string label: qsTr("Frequency response")

    readonly property int count: values ? values.length : 0
    // The vertical range: at least 30 dB, set to the values, in whole 6 dB steps.
    readonly property real peak: {
        let most = -1e9;
        for (let i = 0; i < count; ++i) {
            most = Math.max(most, values[i]);
        }
        return count > 0 ? Math.ceil((most + 1) / 6) * 6 : 6;
    }
    readonly property real floorDb: {
        let least = 1e9;
        for (let i = 0; i < count; ++i) {
            least = Math.min(least, values[i]);
        }
        const wanted = count > 0 ? Math.floor((least - 1) / 6) * 6 : -24;
        return Math.min(wanted, peak - 30);
    }
    readonly property real plotX: 34
    readonly property real plotHeight: Math.max(0, height - 20)
    readonly property real plotWidth: Math.max(0, width - plotX - 6)
    readonly property real span: Math.max(1, (count - 1) * step)

    function xOf(hertz) {
        return plotX + (Math.log2(hertz / first) / span) * plotWidth;
    }
    function yOf(level) {
        return (1 - (level - floorDb) / (peak - floorDb)) * plotHeight;
    }

    implicitHeight: 96
    Accessible.role: Accessible.Chart
    Accessible.name: root.label
    Accessible.description: count > 0
        ? qsTr("From %1 to %2 dB, 62 Hz to 12 kHz").arg(Math.round(floorDb)).arg(Math.round(peak))
        : qsTr("Not read yet")

    Rectangle {
        x: root.plotX
        width: root.plotWidth
        height: root.plotHeight
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    // The levels, every 12 dB.
    Repeater {
        model: root.count > 0 ? Math.floor((root.peak - root.floorDb) / 12) + 1 : 0

        delegate: Text {
            required property int index

            readonly property real level: root.peak - index * 12

            x: 0
            width: root.plotX - 6
            y: root.yOf(level) - height / 2
            horizontalAlignment: Text.AlignRight
            text: String(level)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.faint
            Accessible.ignored: true
        }
    }

    // The frequencies, a line at each.
    Repeater {
        model: [100, 1000, 10000]

        delegate: Item {
            required property int modelData

            readonly property real at: root.xOf(modelData)

            visible: root.count > 0 && at >= root.plotX && at <= root.plotX + root.plotWidth
            Accessible.ignored: true

            Rectangle {
                x: parent.at
                width: 1
                height: root.plotHeight
                color: Theme.line
            }
            Text {
                x: parent.at - width / 2
                y: root.plotHeight + 2
                text: modelData >= 1000 ? qsTr("%1 kHz").arg(modelData / 1000)
                                        : qsTr("%1 Hz").arg(modelData)
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption
                color: Theme.faint
            }
        }
    }

    Shape {
        x: 0
        y: 0
        width: root.width
        height: root.plotHeight
        visible: root.count > 1
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: root.tint
            strokeWidth: 1.5
            fillColor: "transparent"
            joinStyle: ShapePath.RoundJoin

            PathPolyline {
                path: {
                    const points = [];
                    for (let i = 0; i < root.count; ++i) {
                        points.push(Qt.point(root.plotX + (i / (root.count - 1)) * root.plotWidth,
                                             root.yOf(root.values[i])));
                    }
                    return points;
                }
            }
        }
    }
}
