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
    /// It heads a sheet over the window, which closes without closing the effect.
    property bool inSheet: false
    signal closed()
    property color tint: Theme.accent
    /// Where the preset and A/B go (ADR-0413, sections 6 and 7): items put
    /// here sit between the name and the reset.
    default property alias tools: toolRow.data

    readonly property string presetText: root.editor.openPreset.length > 0
        ? (root.editor.openPresetEdited ? qsTr("%1 (changed)").arg(root.editor.openPreset)
                                        : root.editor.openPreset)
        : qsTr("Presets")
    readonly property string copyText: root.editor.abSide === "A" ? qsTr("A → B") : qsTr("B → A")

    // Measured from their words: a hidden button gives no width of its own.
    function buttonWidth(words: string): real {
        return Math.ceil(metrics.advanceWidth(words)) + 28;
    }

    /// How much of the header has gone into its menu for want of room, what
    /// matters least first: 1 the reset, 2 the copy to the other setting too,
    /// 3 the A/B switch too, 4 the presets too.
    readonly property int folded: {
        const offered = root.editor.presetsOffered;
        const fixed = power.width + close.width + Math.min(title.implicitWidth, Theme.scaled(72))
                      + (toolRow.width > 0 ? toolRow.width + 8 : 0) + 30;
        // The icon before the preset's name takes 23 more.
        const room = root.width - fixed
                     - (offered ? Math.min(200, buttonWidth(presetText) + 23) : 0);
        const side = offered ? buttonWidth(root.editor.abSide) + 4 : 0;
        const copy = offered ? buttonWidth(copyText) + 4 : 0;
        if (room >= side + copy + buttonWidth(qsTr("Reset")) + 4)
            return 0;
        const left = room - more.implicitWidth - 4;
        if (left >= side + copy)
            return 1;
        if (left >= side)
            return 2;
        return left >= 0 ? 3 : 4;
    }

    function togglePresets() {
        presetLoader.active = true;
        const popup = presetLoader.item;
        if (popup.opened)
            popup.close();
        else
            popup.open();
    }

    FontMetrics {
        id: metrics

        font.pixelSize: Theme.fontBody
    }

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
        visible: root.editor.presetsOffered && root.folded < 4

        TextButton {
            id: presetButton

            objectName: "effectViewPreset"
            implicitHeight: Theme.toolSmall
            width: Math.min(implicitWidth, 200)
            iconPath: Icons.chevronDown
            text: root.presetText
            tells: false
            Accessible.name: qsTr("Presets of %1").arg(root.editor.openName)
            // No tip over the list it opens.
            ToolTip.visible: hovered && !(presetLoader.item?.visible ?? false)
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: (cut ? root.presetText + "\n" : "")
                          + qsTr("Choose a preset, hearing each as you go, or save these values")
            onClicked: root.togglePresets()
        }
        TextButton {
            objectName: "effectViewAB"
            visible: root.folded < 3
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
            visible: root.folded < 2
            implicitHeight: Theme.toolSmall
            text: root.copyText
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
        anchors.right: endRow.left
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6
    }
    Row {
        id: endRow

        anchors.right: close.left
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter

        TextButton {
            id: reset

            objectName: "effectViewReset"
            visible: root.folded === 0
            text: qsTr("Reset")
            enabled: !root.editor.openAtDefaults
            Accessible.name: qsTr("Reset %1 to its defaults").arg(root.editor.openName)
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: qsTr("Put every value back to its default")
            onClicked: root.editor.resetOpen()
        }
        IconButton {
            id: more

            objectName: "effectViewMore"
            // Its tip stays away while what it opened is there.
            property bool menuOpen: (menuLoader.item?.visible ?? false)
                                    || (presetLoader.item?.visible ?? false)
            visible: root.folded > 0
            iconPath: Icons.more
            tip: qsTr("More actions for %1").arg(root.editor.openName)
            onClicked: {
                menuLoader.active = true;
                menuLoader.item.popup(more, 0, more.height + 2);
            }
        }
    }
    // Keep the popups out of the effect view's construction and reuse them
    // after first use.
    Loader {
        id: presetLoader

        active: false
        sourceComponent: EffectPresetPopup {
            parent: presetRow.visible ? presetButton : more
            y: parent.height + 2
            editor: root.editor
        }
    }
    Loader {
        id: menuLoader

        active: false
        sourceComponent: AppMenu {
            AppMenuItem {
                shown: root.folded > 3 && root.editor.presetsOffered
                text: qsTr("Presets…")
                onTriggered: root.togglePresets()
            }
            AppMenuItem {
                shown: root.folded > 2 && root.editor.presetsOffered
                text: root.editor.abSide === "A" ? qsTr("Switch to setting B")
                                                 : qsTr("Switch to setting A")
                onTriggered: root.editor.switchAB()
            }
            AppMenuItem {
                shown: root.folded > 1 && root.editor.presetsOffered
                text: root.editor.abSide === "A" ? qsTr("Copy A to B") : qsTr("Copy B to A")
                onTriggered: root.editor.copyAB()
            }
            AppMenuItem {
                text: qsTr("Reset")
                enabled: !root.editor.openAtDefaults
                onTriggered: root.editor.resetOpen()
            }
        }
    }
    IconButton {
        id: close

        objectName: "effectViewClose"
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        iconPath: Icons.close
        tip: qsTr("Close %1").arg(root.editor.openName)
        onClicked: {
            if (root.inSheet)
                root.closed();
            else
                root.editor.openId = 0;
        }
    }
}
