// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

// Drag the label or the rail. The readout may take clicks for numeric entry.
// Filled, the whole of it is the rail, with its words over it.
GestureSlider {
    id: root
    required property color tint
    required property string label
    required property real readoutWidth
    property real origin: 0
    property int inset: 4
    property int textSize: Theme.fontCaption
    property color ink: Theme.ink
    property bool filled: false
    property int railHeight: filled ? height : 4
    readonly property real textHeight: filled ? height : height - rail.height
    signal menuRequested()

    padding: 0
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    handle: null
    Keys.onMenuPressed: menuRequested()
    HoverHandler { cursorShape: Qt.SizeHorCursor }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested()
    }
    contentItem: PlainLabel {
        text: root.label
        leftPadding: root.inset
        rightPadding: root.readoutWidth + root.inset + Math.min(root.inset, 2)
        bottomPadding: root.height - root.textHeight
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: root.textSize
        color: root.ink
    }
    background: Rectangle {
        color: root.hovered || root.pressed ? Qt.tint(Theme.surface, Theme.hover) : Theme.surface
        border.color: root.visualFocus ? Theme.accentInk : "transparent"
        radius: root.filled ? rail.radius : 0
        Rectangle {
            id: rail
            readonly property real zero: (root.mirrored ? 1 - root.origin : root.origin) * width
            readonly property real end: root.visualPosition * width
            anchors.bottom: parent.bottom
            width: parent.width
            height: root.railHeight
            radius: root.filled ? Theme.radiusSmall : 0
            color: root.filled && (root.hovered || root.pressed) ? Qt.tint(Theme.desk, Theme.hover) : Theme.desk
            border.width: root.filled && root.visualFocus ? 2 : 0
            border.color: Theme.accentInk
            Rectangle {
                x: Math.min(rail.zero, rail.end)
                width: Math.abs(rail.end - rail.zero)
                height: parent.height
                // Round only where it meets the rail's own ends.
                topLeftRadius: x < 1 ? rail.radius : 0
                bottomLeftRadius: topLeftRadius
                topRightRadius: x + width > rail.width - 1 ? rail.radius : 0
                bottomRightRadius: topRightRadius
                color: root.filled ? Qt.alpha(root.tint, root.hovered || root.pressed ? 0.46 : 0.34) : root.tint
            }
            Rectangle {
                visible: root.origin > 0 && root.origin < 1 && !(root.filled && root.label.length === 0 && root.value === root.origin)
                x: Math.floor(rail.zero)
                width: 1
                height: parent.height
                color: Theme.gauge
                opacity: root.hovered || root.pressed || root.visualFocus ? 1 : 0.4
            }
        }
    }
}
