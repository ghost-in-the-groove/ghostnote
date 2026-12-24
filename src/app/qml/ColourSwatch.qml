// SPDX-License-Identifier: AGPL-3.0-or-later
// One colour to choose, a dot on the score's page.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: swatch

    required property bool chosen
    required property color shown

    implicitWidth: Theme.scaled(24)
    implicitHeight: Theme.scaled(24)
    hoverEnabled: true
    Accessible.role: Accessible.RadioButton
    Accessible.name: text
    Accessible.checked: chosen
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    background: Rectangle {
        radius: width / 2
        color: Theme.page
        border.width: swatch.visualFocus || swatch.chosen ? 2 : 1
        border.color: swatch.visualFocus || swatch.chosen ? Theme.accentInk
                                                          : swatch.hovered ? Theme.faint : Theme.line
    }
    contentItem: Item {
        Rectangle {
            anchors.centerIn: parent
            width: Math.round(swatch.width * 0.58)
            height: width
            radius: width / 2
            color: swatch.shown
        }
    }

    ToolTip.visible: hovered
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: text
}
