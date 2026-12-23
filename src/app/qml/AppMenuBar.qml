// SPDX-License-Identifier: AGPL-3.0-or-later
// The menus, on the command bar: every command by name, with its keys.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuBar {
    id: root

    spacing: 0
    padding: 0

    background: Item {}

    delegate: MenuBarItem {
        id: barItem
        HoverHandler { cursorShape: barItem.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

        implicitHeight: 24
        // Tab reaches each menu, and Space, Enter or Down opens it (ADR-0235).
        focusPolicy: Qt.TabFocus
        Keys.onDownPressed: barItem.click()
        Accessible.name: text.replace("&", "")
        leftPadding: 8
        rightPadding: 8
        topPadding: 0
        bottomPadding: 0

        // The name without the mark of its Alt key.
        contentItem: Label {
            text: barItem.text.replace("&", "")
            font.pixelSize: Theme.fontBody
            color: Theme.pearl
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
        }

        background: Rectangle {
            radius: Theme.radiusSmall
            color: barItem.down || barItem.highlighted ? Theme.nightPressed
                                                       : barItem.hovered ? Theme.nightHover
                                                                         : "transparent"
            border.width: barItem.visualFocus ? 2 : 0
            border.color: Theme.lilac
        }
    }
}
