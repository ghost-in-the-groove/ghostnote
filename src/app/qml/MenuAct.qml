// SPDX-License-Identifier: AGPL-3.0-or-later
// A row that does its work and leaves its menu open (ADR-0502): a switch, a
// step, a choice to compare. What it does goes in `onTurned`, which its keys
// and the palette run too.
import QtQuick
import Ghostnote.App

AppMenuItem {
    id: root

    /// False for a row that closes the menu as any other does.
    property bool stays: true

    signal turned()

    // The menu closes with every triggered(): a click on the row stops here.
    onTriggered: turned()
    Keys.onPressed: event => {
        if (!stays || ![Qt.Key_Return, Qt.Key_Enter, Qt.Key_Space, Qt.Key_Select].includes(event.key))
            return;
        event.accepted = true;
        if (!event.isAutoRepeat)
            turned();
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.stays
        cursorShape: Qt.PointingHandCursor
        onClicked: root.turned()
    }
}
