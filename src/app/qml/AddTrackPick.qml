// SPDX-License-Identifier: AGPL-3.0-or-later
// What is chosen from a list that is more than names, in the Add track window
// (ADR-0485): it opens the sheet that is its child under it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    /// What it is, for who cannot see it.
    required property string label
    property string detail
    property bool warns: false
    required property Sheet sheet

    implicitWidth: Theme.scaled(160)
    implicitHeight: Theme.control
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.ComboBox
    Accessible.name: label
    Accessible.description: detail.length > 0 ? text + ", " + detail : text

    // The press outside that closes the sheet is this one's when it is open.
    property bool wasOpen: false
    onPressed: wasOpen = sheet.visible
    onClicked: {
        if (!wasOpen)
            sheet.open();
        wasOpen = false;
    }
    Keys.onDownPressed: sheet.open()
    Keys.onReturnPressed: sheet.open()
    Keys.onEnterPressed: sheet.open()

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.down || root.sheet.visible ? Theme.pressed : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? Theme.accentInk : Theme.line
    }
    contentItem: Item {
        PlainLabel {
            id: words

            x: Theme.scaled(10)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, more.x - x - Theme.scaled(6) - (warning.visible ? warning.width : 0))
            text: root.text
            font.pixelSize: Theme.fontBody
            color: Theme.ink
            elide: Text.ElideRight
        }
        PlainLabel {
            visible: root.detail.length > 0
            x: words.x + words.width + Theme.scaled(8)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, more.x - x - Theme.scaled(6))
            text: root.detail
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            elide: Text.ElideRight
        }
        Icon {
            id: warning

            visible: root.warns
            x: more.x - width - Theme.scaled(4)
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(16)
            height: width
            path: Icons.warning
            color: Theme.warning
        }
        Icon {
            id: more

            x: parent.width - width - Theme.scaled(8)
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(14)
            height: width
            path: Icons.chevronDown
            color: Theme.inkSoft
        }
    }
}
