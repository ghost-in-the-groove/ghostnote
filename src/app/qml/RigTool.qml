// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    required property string tip
    property string path
    property bool selected: false
    property bool framed: false
    property int labelSize: Theme.fontSmall
    property color labelColor: RigIcons.silver

    implicitHeight: 32
    implicitWidth: Math.max(38, content.implicitWidth + 16)
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    opacity: enabled ? 1 : 0.4
    Accessible.name: tip
    Accessible.checked: selected
    ToolTip.visible: hovered || visualFocus
    ToolTip.text: tip
    ToolTip.delay: Theme.tipDelay
    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    background: Rectangle {
        radius: 5
        color: root.down ? "#31423f" : root.selected ? "#213832" : root.hovered || root.framed ? "#242a30" : "transparent"
        border.color: root.visualFocus ? RigIcons.mint : root.selected ? "#34574e" : root.framed ? RigIcons.edge : "transparent"
    }
    contentItem: Item {
        Row {
            id: content
            anchors.centerIn: parent
            spacing: 5
            Icon {
                visible: root.path.length > 0
                anchors.verticalCenter: parent.verticalCenter
                path: root.path
                width: 18
                height: 18
                lineWidth: path === RigIcons.grid ? 3 : 1.8
                color: root.selected ? RigIcons.mint : RigIcons.silver
            }
            PlainLabel {
                visible: root.text.length > 0
                anchors.verticalCenter: parent.verticalCenter
                text: root.text
                font.pixelSize: root.labelSize
                font.bold: true
                color: root.selected ? RigIcons.mint : root.labelColor
            }
        }
    }
}
