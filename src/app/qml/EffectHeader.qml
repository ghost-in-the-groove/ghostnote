// SPDX-License-Identifier: AGPL-3.0-or-later
// The header of an effect's full view (ADR-0413): its switch, its name, its
// presets and A/B (sections 6 and 7, ADR-0457), a reset to its defaults and
// the way back to the strip. The switch, the reset, a preset chosen and a
// switch between A and B are each one undo step.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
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
        width: Math.min(implicitWidth, Math.max(0, presetRow.x - x - 12))
        text: root.editor.openName
        elide: Text.ElideRight
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        color: root.editor.openBypassed ? Theme.inkSoft : Theme.ink
    }
    // The preset chosen last (or "Presets"), which opens the list, then A/B
    // and the copy of the setting shown to the other.
    Row {
        id: presetRow

        objectName: "effectViewPresets"
        anchors.right: toolRow.left
        anchors.rightMargin: toolRow.children.length > 0 ? 8 : 0
        anchors.verticalCenter: parent.verticalCenter
        width: visible ? implicitWidth : 0
        spacing: 4
        visible: root.editor.presetsOffered

        TextButton {
            id: presetButton

            objectName: "effectViewPreset"
            implicitHeight: Theme.toolSmall
            width: Math.min(implicitWidth, 200)
            iconPath: Icons.chevronDown
            text: root.editor.openPreset.length > 0
                  ? (root.editor.openPresetEdited ? qsTr("%1 (changed)").arg(root.editor.openPreset)
                                                  : root.editor.openPreset)
                  : qsTr("Presets")
            Accessible.name: qsTr("Presets of %1").arg(root.editor.openName)
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: qsTr("Choose a preset, hearing each as you go, or save these values")
            onClicked: {
                presetLoader.active = true;
                const popup = presetLoader.item;
                if (popup.opened)
                    popup.close();
                else
                    popup.open();
            }

            // Keep the popup out of the effect view's construction and reuse it after first use.
            Loader {
                id: presetLoader

                active: false
                sourceComponent: EffectPresetPopup {
                    parent: presetButton
                    y: presetButton.height + 2
                    editor: root.editor
                }
            }
        }
        TextButton {
            objectName: "effectViewAB"
            implicitHeight: Theme.toolSmall
            text: root.editor.abSide
            Accessible.name: qsTr("Setting %1 of two: switch to the other").arg(root.editor.abSide)
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: root.editor.abSide === "A" ? qsTr("Switch to setting B")
                                                     : qsTr("Switch to setting A")
            onClicked: root.editor.switchAB()
        }
        TextButton {
            objectName: "effectViewCopyAB"
            implicitHeight: Theme.toolSmall
            text: root.editor.abSide === "A" ? qsTr("A → B") : qsTr("B → A")
            Accessible.name: root.editor.abSide === "A" ? qsTr("Copy A to B") : qsTr("Copy B to A")
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: Accessible.name
            onClicked: root.editor.copyAB()
        }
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
