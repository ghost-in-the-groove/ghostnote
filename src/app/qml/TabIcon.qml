// SPDX-License-Identifier: AGPL-3.0-or-later
// The icon of a panel, on its tab or its button (ADR-0488): line work and one
// piece that takes a colour of its own while the panel is open.
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    /// Which one, by its name in Icons.tabs.
    required property string kind
    property color color: Theme.inkSoft
    /// The colour of the piece that lights.
    property color lit: color
    readonly property var drawing: Icons.tabs[kind] ?? Icons.tabs["tracks"]

    implicitWidth: Theme.icon
    implicitHeight: Theme.icon

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: Math.min(root.width, root.height) / 24
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: root.color
            strokeWidth: 1.7
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.drawing.line }
        }
        ShapePath {
            strokeColor: root.color
            strokeWidth: 2.8
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            PathSvg { path: root.drawing.bold ?? "" }
        }
        ShapePath {
            strokeColor: "transparent"
            strokeWidth: 0
            fillColor: root.color
            PathSvg { path: root.drawing.solid ?? "" }
        }
        ShapePath {
            strokeColor: root.lit
            strokeWidth: 1.7
            fillColor: root.lit
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.drawing.lit }
        }
    }
}
