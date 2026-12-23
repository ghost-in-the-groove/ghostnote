// SPDX-License-Identifier: AGPL-3.0-or-later
// A line of a sheet of the Add track window (ADR-0485): a name, and what goes
// with it at the right. The arrows go from one to the next.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    property string detail
    property bool chosen: false

    implicitHeight: Theme.control
    implicitWidth: name.implicitWidth + more.implicitWidth + Theme.scaled(48)
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.RadioButton
    Accessible.name: detail.length > 0 ? text + ", " + detail : text
    Accessible.checked: chosen
    Keys.onReturnPressed: click()
    Keys.onEnterPressed: click()

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.chosen ? Theme.accentWash : root.hovered || root.visualFocus ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accentInk
    }
    contentItem: Item {
        PlainLabel {
            id: name

            x: Theme.scaled(10)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, parent.width - 2 * x)
            text: root.text
            font.pixelSize: Theme.fontBody
            color: root.chosen ? Theme.accentInk : Theme.ink
            elide: Text.ElideRight
        }
        PlainLabel {
            id: more

            anchors.right: parent.right
            anchors.rightMargin: Theme.scaled(10)
            anchors.verticalCenter: parent.verticalCenter
            text: root.detail
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
    }
}
