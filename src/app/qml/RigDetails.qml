// SPDX-License-Identifier: AGPL-3.0-or-later
// Everything of the rig's open block, over the window, until the block goes.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    required property RigEditor editor
    property MeterHub meters

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(1080, (parent?.width ?? 1080) - 36)
    height: Math.min(570, (parent?.height ?? 570) - 36)
    enter: null
    exit: null
    modal: true
    focus: true
    contentItem: Loader {
        active: root.visible && root.editor.openId > 0
        sourceComponent: EffectView {
            objectName: "rigView"
            editor: root.editor
            files: root.editor.files
            meters: root.meters
        }
    }
    Connections {
        target: root.editor
        function onOpenChanged() {
            if (root.editor.openId === 0)
                root.close();
        }
    }
}
