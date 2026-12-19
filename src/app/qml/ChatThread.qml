// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ListView {
    id: thread
    required property ChatController controller
    property bool canRetry: false
    signal retry(string prompt)

    clip: true
    reuseItems: true
    spacing: Theme.scaled(15)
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
        required property string replyTime
        readonly property bool mine: speaker === "player"
        readonly property bool answer: speaker === "answer"
        property bool expanded: false
        width: thread.width - Theme.scaled(9)
        spacing: Theme.scaled(4)
        ListView.onReused: expanded = false

        RowLayout {
            Layout.fillWidth: true
            visible: !line.mine && line.speaker !== "usage"
            ChatMark {
                visible: line.answer
                service: thread.controller.speakerName
            }
            Label {
                Layout.maximumWidth: Math.max(0, line.width - Theme.tool * 3)
                textFormat: Text.PlainText
                elide: Text.ElideRight
                text: line.answer ? (thread.controller.speakerName || qsTr("Reply"))
                      : line.speaker === "thought" ? qsTr("Thinking")
                      : line.speaker === "tool" ? qsTr("Action") : qsTr("Ghostnote")
                color: line.answer ? Theme.ink : Theme.inkSoft
                font.pixelSize: line.answer ? Theme.fontBody : Theme.fontSmall
                font.bold: true
            }
            Label {
                visible: line.answer && line.replyTime.length > 0
                text: line.replyTime
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }
            Item { Layout.fillWidth: true }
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
            Layout.alignment: line.mine ? Qt.AlignRight : Qt.AlignLeft
            Layout.maximumWidth: line.width * (line.mine ? 0.88 : 1)
            textFormat: Text.PlainText
            visible: text.length > 0
            text: line.bodyText
            wrapMode: Text.Wrap
            padding: line.mine ? Theme.scaled(12) : 0
            color: line.mine || line.answer ? Theme.ink : Theme.inkSoft
            font.pixelSize: line.mine || line.answer ? Theme.fontBody : Theme.fontSmall
            lineHeight: 1.15
            Accessible.name: line.mine ? qsTr("You") + " " + text : text
            background: Rectangle {
                visible: line.mine
                radius: Theme.scaled(15)
                bottomRightRadius: Theme.scaled(4)
                color: Theme.accentWash
            }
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
        RowLayout {
            visible: line.answer
            IconButton {
                iconPath: "M9 8 H19 Q21 8 21 10 V19 Q21 21 19 21 H10 Q8 21 8 19 V10 Q8 8 9 8 M4 16 H3 V3 H16 V4"
                tip: qsTr("Copy reply")
                onClicked: thread.controller.copyReply(line.index)
            }
            IconButton {
                visible: thread.canRetry
                iconPath: Icons.redo
                tip: qsTr("Edit previous prompt")
                onClicked: thread.retry(thread.controller.promptBefore(line.index))
            }
        }
    }
}
