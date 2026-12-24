// SPDX-License-Identifier: AGPL-3.0-or-later
// Everything of the chosen effect at any height of the panel (ADR-0484): its
// full view over the window, above the panel it was asked from.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root

    required property var desk
    readonly property EffectChainEditor editor: desk.editor

    objectName: "effectSheet"
    parent: Overlay.overlay
    width: Math.min(Theme.scaled(720), (parent?.width ?? 800) - 32)
    height: Math.min(Theme.scaled(620), (parent?.height ?? 600) - 48)
    x: Math.round(((parent?.width ?? 0) - width) / 2)
    y: Math.round(((parent?.height ?? 0) - height) / 2)
    padding: 0
    focus: true
    onClosed: desk.keyboardRest.forceActiveFocus()
    // The effect went, or another chain came.
    Connections {
        target: root.editor
        function onOpenChanged() {
            if (root.editor.open < 0)
                root.close();
        }
    }
    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line
        Elevation { radius: parent.radius }
    }
    contentItem: EffectView {
        objectName: "effectView"
        editor: root.editor
        meters: root.desk.meters
        chainPoint: root.editor.chain === "track" ? "track:" + root.editor.track : root.editor.chain
        tint: root.desk.hue(root.desk.channel)
        inSheet: true
        onClosed: root.close()
    }
}
