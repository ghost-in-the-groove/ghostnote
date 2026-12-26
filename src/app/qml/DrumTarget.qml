// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

AbstractButton {
    id: surfaceButton

    required property int code
    required property real faceHeight
    required property bool pedal
    /// What is seen of its rim, in the art, at `artScale` here; empty for the
    /// whole of it.
    required property string rimSeen
    required property real artScale
    required property bool selected
    required property bool lit
    required property bool upcoming
    required property bool labels
    required property bool leftHanded
    required property real tilt
    // The projected footboard slopes sideways, while its toe and heel
    // stay almost horizontal. Keep its silhouette inside the button.
    readonly property real slant: pedal ? -faceHeight * Math.tan(tilt * Math.PI / 180) : 0
    signal strike(int stroke)

    objectName: "drumTarget" + code
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.name: text
    ToolTip.visible: hovered && !labels
    ToolTip.text: text
    ToolTip.delay: Theme.tipDelay
    padding: 0
    background: null
    contentItem: Item {}
    // Extend the playable surface over the shell, leaving the corners
    // transparent for the stands, cymbals and drums behind it.
    containmentMask: QtObject {
        function contains(p: point): bool {
            if (p.x < 0 || p.y < 0 || p.x >= surfaceButton.width || p.y >= surfaceButton.height)
                return false;
            if (surfaceButton.pedal)
                return contour.contains(p);
            const x = 2 * p.x / surfaceButton.width - 1;
            const y = Math.max(0, 1 - 2 * p.y / surfaceButton.faceHeight,
                               1 - 2 * (surfaceButton.height - p.y) / surfaceButton.faceHeight);
            return x * x + y * y <= 1;
        }
    }

    onClicked: {
        const x = 2 * pressX / width - 1;
        const y = 2 * pressY / faceHeight - 1;
        const r = Math.sqrt(x * x + y * y);
        const pointer = !visualFocus && pressX >= 0 && pressY >= 0;
        if (pointer && code === 51 && r < 0.25)
            strike(53);
        else if (pointer && code === 51 && r > 0.84)
            strike(93);
        else if (pointer && code === 38 && r > 0.85 && r <= 1)
            strike(37);
        else
            strike(code);
    }

    Item {
        id: rim
        width: surfaceButton.width
        height: surfaceButton.faceHeight
        rotation: surfaceButton.pedal ? 0 : surfaceButton.tilt
        readonly property color ink: surfaceButton.upcoming && !surfaceButton.lit && !surfaceButton.selected
            ? "#6ee2cb" : Theme.lilac
        opacity: surfaceButton.lit || surfaceButton.down || surfaceButton.visualFocus ? 1
            : surfaceButton.hovered || surfaceButton.selected ? 0.88 : surfaceButton.upcoming ? 0.7 : 0
        Behavior on opacity { NumberAnimation { duration: surfaceButton.lit ? 0 : 140 } }

        function boardPath(): string {
            const d = surfaceButton.slant;
            const w = width - Math.abs(d);
            const x = Math.max(0, -d);
            const y = height;
            const r = w * 0.21;
            return "M" + (x + r) + " 0 H" + (x + w - r)
                + " Q" + (x + w) + " 0 " + (x + w + d * 0.12) + " " + r
                + " L" + (x + w + d * 0.88) + " " + (y - r)
                + " Q" + (x + w + d) + " " + y + " " + (x + w + d - r) + " " + y
                + " H" + (x + d + r)
                + " Q" + (x + d) + " " + y + " " + (x + d * 0.88) + " " + (y - r)
                + " L" + (x + d * 0.12) + " " + r + " Q" + x + " 0 " + (x + r) + " 0Z";
        }

        Shape {
            id: contour
            width: parent.width
            height: parent.height
            scale: surfaceButton.rimSeen.length > 0 ? surfaceButton.artScale : 1
            transformOrigin: Item.TopLeft
            preferredRendererType: Shape.CurveRenderer
            containsMode: Shape.FillContains
            ShapePath {
                strokeColor: rim.ink
                strokeWidth: (surfaceButton.lit || surfaceButton.visualFocus ? 2.4 : 1.8)
                    / (surfaceButton.rimSeen.length > 0 ? surfaceButton.artScale : 1)
                fillColor: surfaceButton.rimSeen.length > 0 ? "transparent" : Qt.alpha(rim.ink, surfaceButton.down ? 0.35 :
                    surfaceButton.pedal ? (surfaceButton.lit ? 0.44 : 0.14) : surfaceButton.lit ? 0.16 : 0.08)
                PathSvg {
                    path: surfaceButton.rimSeen.length > 0 ? surfaceButton.rimSeen
                        : surfaceButton.pedal ? rim.boardPath()
                        : "M0 " + rim.height / 2 + "a" + rim.width / 2 + " " + rim.height / 2
                        + " 0 1 1 " + rim.width + " 0a" + rim.width / 2 + " " + rim.height / 2
                        + " 0 1 1 " + (-rim.width) + " 0Z"
                }
            }
        }
    }

    Rectangle {
        visible: surfaceButton.labels
        anchors.horizontalCenter: parent.horizontalCenter
        y: (surfaceButton.faceHeight - height) / 2
        width: label.implicitWidth + 10
        height: label.implicitHeight + 4
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.night, 0.88)
        transform: Scale { origin.x: label.parent.width / 2; xScale: surfaceButton.leftHanded ? -1 : 1 }
        PlainLabel {
            id: label
            anchors.centerIn: parent
            text: surfaceButton.text
            color: Theme.pearl
            font.pixelSize: Theme.fontCaption
        }
    }
}
