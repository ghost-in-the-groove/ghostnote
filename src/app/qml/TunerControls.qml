// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    implicitHeight: Theme.control
    implicitWidth: Math.max(Theme.scaled(82), label.implicitWidth + 4)
    padding: 0
    checkable: true
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
    HoverHandler { cursorShape: Qt.PointingHandCursor }

    contentItem: Text {
        id: label
        rightPadding: root.indicator.width + 10
        text: root.text
        elide: Text.ElideRight
        color: root.hovered ? Theme.ink : Theme.inkSoft
        font.pixelSize: Theme.fontBody
        font.weight: Font.Medium
        verticalAlignment: Text.AlignVCenter
    }
    indicator: Rectangle {
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: Theme.scaled(39)
        implicitHeight: Theme.scaled(21)
        radius: height / 2
        color: root.checked ? Theme.accent : Theme.gauge
        border.color: root.visualFocus ? Theme.ink : "transparent"
        Rectangle {
            x: root.checked ? parent.width - width - 3 : 3
            y: 3
            height: parent.height - 6
            width: height
            radius: height / 2
            color: Theme.pearl
            Behavior on x { NumberAnimation { duration: Theme.motion(100) } }
        }
    }
}
