// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawing of a switch: what it is in turns it (SwitchRow, AppMenuItem).
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    property bool on: false

    width: Theme.scaled(34)
    height: Theme.scaled(20)
    radius: height / 2
    color: on ? Theme.accent : Theme.faint

    Behavior on color { ColorAnimation { duration: Theme.calm } }

    Rectangle {
        x: root.on ? parent.width - width - 3 : 3
        anchors.verticalCenter: parent.verticalCenter
        width: parent.height - 6
        height: width
        radius: width / 2
        color: root.on ? Theme.accentText : "#ffffff"

        Behavior on x { NumberAnimation { duration: Theme.calm } }
    }
}
