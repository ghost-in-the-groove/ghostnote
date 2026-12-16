// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ListView {
    id: thread
    required property ChatController controller

    clip: true
    reuseItems: true
    spacing: Theme.scaled(14)
    ScrollBar.vertical: ScrollBar {}
    onCountChanged: Qt.callLater(positionViewAtEnd)
    onContentHeightChanged: {
        if (!moving && contentY + height >= contentHeight - Theme.panelRow)
            Qt.callLater(positionViewAtEnd);
    }

    delegate: ColumnLayout {
        id: line

        required property int index
        required property string speaker
        required property string bodyText
        required property string details
        property bool expanded: false

        width: thread.width - Theme.scaled(12)
        spacing: Theme.scaled(4)
        ListView.onReused: expanded = false
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: line.speaker === "player" ? qsTr("You") : line.speaker === "answer" ? qsTr("Reply")
                        : line.speaker === "thought" ? qsTr("Thinking") : line.speaker === "tool" ? qsTr("Action") : qsTr("Ghostnote")
                color: line.speaker === "player" ? Theme.accentText : Theme.inkSoft
                font.pixelSize: Theme.fontSmall
                font.bold: true
            }
            IconButton {
                visible: line.index === thread.controller.undoRow
                iconPath: Icons.undo
                tip: qsTr("Undo turn")
                onClicked: thread.controller.undo()
            }
            IconButton {
                visible: line.details.length > 0
                iconPath: line.expanded ? Icons.chevronUp : Icons.chevronDown
                tip: qsTr("Show or hide details")
                onClicked: line.expanded = !line.expanded
            }
        }
        Label {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            visible: line.bodyText.length > 0
            text: line.bodyText
            wrapMode: Text.Wrap
            color: Theme.ink
            font.pixelSize: Theme.fontBody
            Accessible.name: text
        }
        Label {
            Layout.fillWidth: true
            visible: line.expanded
            textFormat: Text.PlainText
            text: visible ? line.details : ""
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
        }
    }
}
