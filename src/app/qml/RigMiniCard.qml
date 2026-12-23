// SPDX-License-Identifier: AGPL-3.0-or-later
// A block of a stretch of paths (ADR-0441, section 3): a small card that is
// turned off and on, chosen and opened, as the card of a block is. Where it
// stands in the rig, and which path it is on, are the stretch's.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: card

    objectName: "rigMiniCard"

    required property RigEditor editor
    /// The block as the stretch's model gives it: `row` (its place in the
    /// editor's list), `kind`, `name`, `bypassed` and `effectId`.
    required property var block
    property color tint: Theme.accent
    property int baseWidth: 168
    property bool showCost: true

    readonly property bool current: card.editor.current === card.block.row
    readonly property bool opened: card.editor.openId === card.block.effectId
    readonly property bool costsWanted: card.showCost && card.editor.costs.wanted
                                        && card.editor.costs.revision >= 0
    readonly property string costText: card.costsWanted && !card.block.bypassed
                                       ? card.editor.costs.textOf(card.block.effectId) : ""
    readonly property string costTip: card.costText.length > 0
                                      ? card.editor.costs.tipOf(card.block.effectId) : ""
    readonly property bool clipped: card.costsWanted
                                    && card.editor.costs.clippedOf(card.block.effectId)
    readonly property string clipTip: card.clipped
                                     ? card.editor.costs.clipTipOf(card.block.effectId) : ""

    implicitWidth: card.baseWidth
                   + (costLabel.visible ? costLabel.width + 6 : 0)
                   + (clipLight.visible ? clipLight.width + 2 : 0)
    implicitHeight: 34
    radius: Theme.radiusSmall
    color: card.current ? Theme.accentWash : Theme.surface
    border.width: card.activeFocus || card.opened ? 2 : 1
    border.color: card.activeFocus ? Theme.accentInk
                                   : card.opened ? card.tint
                                   : card.current ? Qt.alpha(Theme.accentInk, 0.55)
                                                  : Theme.line
    activeFocusOnTab: true
    Keys.onSpacePressed: card.editor.current = card.block.row
    Keys.onReturnPressed: card.editor.current = card.block.row
    Keys.onEnterPressed: card.editor.current = card.block.row
    Accessible.role: Accessible.ListItem
    Accessible.name: card.block.bypassed
                     ? qsTr("%1, block %2 of %3, off").arg(card.block.name).arg(card.block.row + 1)
                           .arg(card.editor.count)
                     : qsTr("%1, block %2 of %3").arg(card.block.name).arg(card.block.row + 1)
                           .arg(card.editor.count)
    Accessible.description: card.costText
    Accessible.selected: card.current

    TapHandler {
        onTapped: card.editor.current = card.block.row
    }

    IconButton {
        id: powerButton

        objectName: "rigMiniPower"
        x: 3
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: Math.min(28, card.height - 4)
        implicitHeight: Math.min(28, card.height - 4)
        iconPath: Icons.power
        checked: !card.block.bypassed
        tip: card.block.bypassed ? qsTr("Turn %1 on").arg(card.block.name)
                                 : qsTr("Turn %1 off").arg(card.block.name)
        onClicked: {
            card.editor.current = card.block.row;
            card.editor.setBypassed(card.block.row, !card.block.bypassed);
        }
    }
    PlainLabel {
        id: nameLabel

        x: powerButton.x + powerButton.width + 3
        width: Math.max(0, (costLabel.visible ? costLabel.x
                                              : clipLight.visible ? clipLight.x
                                                                  : openButton.x) - x - 4)
        height: card.height
        verticalAlignment: Text.AlignVCenter
        text: card.block.name
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
        color: card.block.bypassed ? Theme.inkSoft : Theme.ink
        Accessible.ignored: true

        HoverHandler {
            id: nameHover
        }
        ToolTip.visible: nameHover.hovered && truncated
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: card.block.name
    }
    PlainLabel {
        id: costLabel

        objectName: "rigMiniCost"
        visible: card.costText.length > 0
        anchors.right: clipLight.visible ? clipLight.left : openButton.left
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        width: visible ? Math.min(implicitWidth, 68) : 0
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignRight
        text: card.costText
        font: Theme.figuresCaption
        color: Theme.inkSoft
        Accessible.ignored: true

        HoverHandler {
            id: costHover
        }
        ToolTip.visible: costHover.hovered && card.costTip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: card.costTip
    }
    ClipLight {
        id: clipLight

        objectName: "rigMiniClip"
        visible: card.clipped
        anchors.right: openButton.left
        anchors.rightMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        tip: card.clipTip
        onCleared: card.editor.costs.clearClip(card.block.effectId)
    }
    TextButton {
        id: openButton

        objectName: "rigMiniOpen"
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        implicitHeight: Math.min(24, card.height - 2)
        text: qsTr("Open")
        Accessible.name: qsTr("Open %1").arg(card.block.name)
        onClicked: {
            card.editor.current = card.block.row;
            card.editor.openId = card.block.effectId;
        }
    }
}
