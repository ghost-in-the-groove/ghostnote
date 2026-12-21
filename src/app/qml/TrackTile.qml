// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's instrument on a wash of its colour, at the head of its row: a
// context action opens its colour and icon choices (ADR-0419, ADR-0474).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    required property color hue
    required property string iconPath
    required property string trackName
    property real size: 24
    property real iconSize: Math.round(size * 0.66)

    implicitWidth: size
    implicitHeight: size
    // Tab reaches it (ADR-0235); a click leaves the keyboard where it was.
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Colour and icon of %1").arg(trackName)

    background: Rectangle {
        radius: Theme.radiusSmall
        color: Qt.alpha(root.hue, root.hovered || root.pressed ? (Theme.dark ? 0.34 : 0.26)
                                                               : (Theme.dark ? 0.22 : 0.14))
        border.width: root.visualFocus ? 2 : root.hovered ? 1 : 0
        border.color: root.visualFocus ? root.hue : Qt.alpha(root.hue, 0.7)
    }
    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            width: root.iconSize
            height: width
            solid: true
            path: root.iconPath
            color: root.hue
        }
    }

    ToolTip.visible: hovered && !pressed
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: qsTr("Change colour or icon")
}
