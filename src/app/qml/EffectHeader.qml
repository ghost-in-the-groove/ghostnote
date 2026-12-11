// SPDX-License-Identifier: AGPL-3.0-or-later
// The header of an effect's full view (ADR-0413): its switch, its name, the
// place of its preset and of A/B, a reset to its defaults and the way back to
// the strip. The switch and the reset are each one undo step.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property EffectChainEditor editor
    property color tint: Theme.accent
    /// Where the preset and A/B go (ADR-0413, sections 6 and 7): items put
    /// here sit between the name and the reset.
    default property alias tools: toolRow.data

    implicitHeight: Theme.panelRow
    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("%1 controls").arg(root.editor.openName)

    // The effect's hue, a line along the top.
    Rectangle {
        width: parent.width
        height: 2
        color: root.editor.openBypassed ? Theme.faint : root.tint
    }
    IconButton {
        id: power

        objectName: "effectViewPower"
        x: 4
        anchors.verticalCenter: parent.verticalCenter
        iconPath: Icons.power
        checked: !root.editor.openBypassed
        tip: root.editor.openBypassed ? qsTr("Turn %1 on").arg(root.editor.openName)
                                      : qsTr("Turn %1 off").arg(root.editor.openName)
        onClicked: root.editor.setOpenBypassed(!root.editor.openBypassed)
    }
    PlainLabel {
        id: title

        objectName: "effectViewName"
        anchors.left: power.right
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(implicitWidth, Math.max(0, toolRow.x - x - 12))
        text: root.editor.openName
        elide: Text.ElideRight
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        color: root.editor.openBypassed ? Theme.inkSoft : Theme.ink
    }
    Row {
        id: toolRow

        objectName: "effectViewTools"
        anchors.right: reset.left
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6
    }
    TextButton {
        id: reset

        objectName: "effectViewReset"
        anchors.right: close.left
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("Reset")
        enabled: !root.editor.openAtDefaults
        Accessible.name: qsTr("Reset %1 to its defaults").arg(root.editor.openName)
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: qsTr("Put every value back to its default")
        onClicked: root.editor.resetOpen()
    }
    IconButton {
        id: close

        objectName: "effectViewClose"
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        iconPath: Icons.close
        tip: qsTr("Close %1").arg(root.editor.openName)
        onClicked: root.editor.openId = 0
    }
}
