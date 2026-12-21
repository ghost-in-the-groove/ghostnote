// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import Ghostnote.App

// Drag the label or the rail. The readout may take clicks for numeric entry.
T.Slider {
    id: root
    required property color tint
    required property string label
    required property real readoutWidth
    property real origin: 0
    property int inset: 4
    readonly property real textHeight: height - rail.height
    signal menuRequested()

    padding: 0
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    handle: null
    Keys.onMenuPressed: menuRequested()
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested()
    }
    contentItem: PlainLabel {
        text: root.label
        leftPadding: root.inset
        rightPadding: root.readoutWidth + root.inset + Math.min(root.inset, 2)
        bottomPadding: rail.height
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: Theme.fontCaption
        color: Theme.ink
    }
    background: Rectangle {
        color: root.hovered || root.pressed ? Qt.tint(Theme.surface, Theme.hover) : Theme.surface
        border.color: root.visualFocus ? Theme.accentInk : "transparent"
        Rectangle {
            id: rail
            readonly property real zero: (root.mirrored ? 1 - root.origin : root.origin) * width
            readonly property real end: root.visualPosition * width
            anchors.bottom: parent.bottom
            width: parent.width
            height: 4
            color: Theme.desk
            Rectangle {
                x: Math.min(rail.zero, rail.end)
                width: Math.abs(rail.end - rail.zero)
                height: parent.height
                color: root.tint
            }
            Rectangle {
                visible: root.origin > 0 && root.origin < 1
                x: Math.floor(rail.zero)
                width: 1
                height: parent.height
                color: Theme.inkSoft
            }
        }
    }
}
