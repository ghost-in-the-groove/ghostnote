// SPDX-License-Identifier: AGPL-3.0-or-later
// A tool of the lower panel's header with its options beside it (ADR-0488).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Row {
    id: root

    property string path
    property string text
    property string tip
    property string optionsTip
    property string actionName
    property string optionsName
    property bool opened: false
    property bool shown: true
    readonly property bool splits: true
    property int tight: (parent as HeadTools)?.tight ?? 0
    readonly property alias optionsButton: options
    readonly property real bare: action.bare + options.width
    readonly property real wordRoom: action.wordRoom

    signal triggered
    signal optionsClicked

    visible: shown

    HeadTool {
        id: action

        objectName: root.actionName
        path: root.path
        text: root.text
        tip: root.tip
        splits: true
        tight: root.tight
        onClicked: root.triggered()
    }
    AbstractButton {
        id: options

        objectName: root.optionsName
        width: Theme.scaled(18)
        height: Theme.toolSmall
        padding: 0
        checked: root.opened
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.name: root.optionsTip
        ToolTip.visible: hovered && !root.opened
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: root.optionsTip
        onClicked: root.optionsClicked()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: options.pressed ? Theme.pressed : options.checked ? Theme.accentWash
                 : options.hovered ? Theme.hover : "transparent"
            border.width: options.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(12)
                height: width
                lineWidth: 2.4
                path: Icons.chevronDown
                color: options.checked ? Theme.accentInk : Theme.inkSoft
            }
        }
    }
}
