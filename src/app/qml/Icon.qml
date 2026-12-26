// SPDX-License-Identifier: AGPL-3.0-or-later
// A line icon drawn from an SVG path on a 24 x 24 grid (Icons): crisp at any
// size and in any colour, no image files.
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    property string path
    property color color: Theme.ink
    property real lineWidth: 1.8
    /// Fill the shape with the colour too (play and pause symbols).
    property bool filled: false
    /// Solid fill with no stroke (e.g. filled Track Icons).
    property bool solid: false

    implicitWidth: Theme.icon
    implicitHeight: Theme.icon

    Shape {
        width: 24
        height: 24
        scale: Math.min(root.width, root.height) / 24
        anchors.centerIn: parent
        preferredRendererType: Shape.CurveRenderer
        // The pictures of instruments are long outlines: worked out beside the
        // frame, they do not hold up the first one of a panel full of them.
        asynchronous: root.solid

        ShapePath {
            strokeColor: root.solid ? "transparent" : root.color
            strokeWidth: root.solid ? 0 : root.lineWidth
            fillColor: (root.solid || root.filled) ? root.color : "transparent"
            fillRule: ShapePath.OddEvenFill
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin

            PathSvg {
                path: root.path
            }
        }
    }
}
