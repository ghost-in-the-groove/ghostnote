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

    readonly property bool current: card.editor.current === card.block.row
    readonly property bool opened: card.editor.openId === card.block.effectId

    implicitWidth: 168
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
    Accessible.selected: card.current

    TapHandler {
        onTapped: card.editor.current = card.block.row
    }

    IconButton {
        objectName: "rigMiniPower"
        x: 3
        y: 3
        implicitWidth: 28
        implicitHeight: 28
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
        x: 34
        width: card.width - 34 - openButton.width - 6
        height: card.height
        verticalAlignment: Text.AlignVCenter
        text: card.block.name
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
        color: card.block.bypassed ? Theme.inkSoft : Theme.ink
    }
    TextButton {
        id: openButton

        objectName: "rigMiniOpen"
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        implicitHeight: 24
        text: qsTr("Open")
        Accessible.name: qsTr("Open %1").arg(card.block.name)
        onClicked: {
            card.editor.current = card.block.row;
            card.editor.openId = card.block.effectId;
        }
    }
}
