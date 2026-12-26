// SPDX-License-Identifier: AGPL-3.0-or-later
// The menus, on the command bar: every command by name, with its keys.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuBar {
    id: root

    /// What its menus draw of each row (ADR-0502), made the first time one opens.
    property Component drawings: null
    property MenuPreviews previews: null

    function draw() {
        if (previews === null && drawings !== null)
            previews = drawings.createObject(root) as MenuPreviews;
    }

    spacing: 0
    padding: 0

    background: Item {}

    delegate: MenuBarItem {
        id: barItem
        HoverHandler {
            id: pointer

            cursorShape: barItem.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }
        // Its menu is made as the pointer rests on it: a press shows it at once
        // (ADR-0494).
        Timer {
            interval: 40
            running: pointer.hovered
            onTriggered: {
                const menu = barItem.menu as AppMenu;
                root.draw();
                if (menu)
                    menu.rowsReady = true;
            }
        }

        implicitHeight: 24
        // Tab reaches each menu, and Space, Enter or Down opens it (ADR-0235).
        focusPolicy: Qt.TabFocus
        Keys.onDownPressed: barItem.click()
        Accessible.name: text.replace("&", "")
        readonly property bool startsGroup: (menu as AppMenu)?.startsGroup === true
        leftPadding: startsGroup ? 17 : 8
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
            Rectangle {
                visible: barItem.startsGroup
                x: -5
                y: 5
                width: 1
                height: parent.height - 10
                color: Theme.nightLine
            }

            anchors.fill: parent
            anchors.leftMargin: barItem.startsGroup ? 9 : 0
            radius: Theme.radiusSmall
            color: barItem.down || barItem.highlighted ? Theme.nightPressed
                                                       : barItem.hovered ? Theme.nightHover
                                                                         : "transparent"
            border.width: barItem.visualFocus ? 2 : 0
            border.color: Theme.lilac
        }
    }
}
