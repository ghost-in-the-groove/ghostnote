// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Shapes
import Ghostnote.App
import "RigLayout.js" as Layout

Shape {
    id: root
    required property Item source
    required property Item target
    required property bool lit
    required property int sourcePort
    required property int targetPort
    readonly property real x1: source ? source.x + source.width : 0
    readonly property real y1: source ? source.y + source.height / 2 + sourcePort * 14 : 0
    readonly property real x2: target ? target.x : 0
    readonly property real y2: target ? target.y + target.height / 2 + targetPort * 14 : 0
    readonly property bool folded: x2 < x1 && Math.abs(y2 - y1) >= 210
    readonly property real reach: folded ? Math.min(42, Math.max(19, (x1 - x2) / 4)) : Layout.bend(x1, x2)
    readonly property real midY: (y1 + y2) / 2

    visible: source !== null && target !== null
    preferredRendererType: Shape.CurveRenderer
    function near(x: real, y: real, radius: real): bool {
        if (folded)
            return Layout.near(x, y, x1, y1, x1, midY, radius, reach) || Layout.near(x, y, x2, midY, x2, y2, radius, -reach) || (x >= x2 && x <= x1 && Math.abs(y - midY) <= radius);
        return Layout.near(x, y, x1, y1, x2, y2, radius, 0);
    }
    component Wire: ShapePath {
        fillColor: "transparent"
        capStyle: ShapePath.RoundCap
        startX: root.x1
        startY: root.y1
        PathCubic {
            control1X: root.x1 + root.reach
            control1Y: root.y1
            control2X: root.folded ? root.x1 + root.reach : root.x2 - root.reach
            control2Y: root.folded ? root.midY : root.y2
            x: root.folded ? root.x1 : root.x2
            y: root.folded ? root.midY : root.y2
        }
        PathLine {
            x: root.x2
            y: root.folded ? root.midY : root.y2
        }
        PathCubic {
            control1X: root.folded ? root.x2 - root.reach : root.x2
            control1Y: root.folded ? root.midY : root.y2
            control2X: root.folded ? root.x2 - root.reach : root.x2
            control2Y: root.y2
            x: root.x2
            y: root.y2
        }
    }
    Wire {
        strokeWidth: root.lit ? 8 : 5
        strokeColor: "#b0050809"
    }
    Wire {
        strokeWidth: root.lit ? 4 : 2.4
        strokeColor: root.lit ? "#ffd078" : "#59d9b8"
    }
}
