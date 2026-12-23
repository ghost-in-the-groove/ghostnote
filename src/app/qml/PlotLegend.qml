// SPDX-License-Identifier: AGPL-3.0-or-later
// What each colour of a display is: a small square and its name. In one line, or
// in as many as its width takes.
import QtQuick
import Ghostnote.App

Flow {
    id: root

    /// `name` and `colour` of each.
    required property var entries
    /// The room after each name.
    property real gap: 12

    Repeater {
        model: root.entries

        delegate: Row {
            required property var modelData

            spacing: 4
            rightPadding: root.gap

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 8
                height: 8
                radius: 2
                color: parent.modelData.colour
                Accessible.ignored: true
            }
            Text {
                text: parent.modelData.name
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                Accessible.ignored: true
            }
        }
    }
}
