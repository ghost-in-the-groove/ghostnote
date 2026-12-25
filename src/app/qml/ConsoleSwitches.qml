// SPDX-License-Identifier: AGPL-3.0-or-later
// The mute and the solo of a track.
import QtQuick
import Ghostnote.App

Row {
    id: root
    required property var strip
    property int textSize: Theme.fontSmall
    /// Letters alone until they are on or under the pointer: for a row of many.
    property bool plain: false
    spacing: 2
    Repeater {
        model: ["mute", "solo"]
        ConsoleButton {
            required property string modelData
            objectName: "console" + (modelData === "solo" ? "Solo" : "Mute") + root.strip.channel
            small: true
            textSize: root.textSize
            width: (root.width - root.spacing) / 2
            height: root.height
            implicitHeight: height
            text: modelData === "solo" ? "S" : "M"
            checked: root.strip.mix[modelData] ?? false
            tint: modelData === "solo" ? Theme.solo : root.plain ? Theme.danger : Theme.dangerInk
            ink: root.plain && !hovered ? Theme.inkSoft : Theme.ink
            inkOn: root.plain ? Theme.desk : Qt.tint(tint, Qt.alpha(Theme.ink, 0.48))
            background: Rectangle {
                radius: Theme.radiusSmall
                color: parent.checked ? Qt.alpha(parent.tint, root.plain ? 1 : 0.35)
                    : parent.hovered ? Theme.pressed : root.plain ? "transparent" : Theme.hover
                border.width: parent.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            hint: modelData === "solo" ? qsTr("Solo · Ctrl+click to clear or recall solos") : qsTr("Mute")
            onTriggered: link => {
                if (link && modelData === "solo")
                    root.strip.desk.backend.toggleSolos();
                else
                    root.strip.change(modelData, checked ? 0 : 1);
            }
        }
    }
}
