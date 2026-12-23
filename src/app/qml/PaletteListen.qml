// SPDX-License-Identifier: AGPL-3.0-or-later
// A round button that plays what the sentence beside it says.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Row {
    id: root

    property alias text: says.text
    property alias saysName: says.objectName
    property bool listens: true
    property string tip

    signal clicked

    spacing: 8

    AbstractButton {
        id: play

        objectName: "hearIt"
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.scaled(26)
        height: width
        visible: root.listens
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.Button
        Accessible.name: root.tip
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: root.tip
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        onClicked: root.clicked()

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: Rectangle {
            radius: width / 2
            color: Theme.accent
            border.width: play.visualFocus ? 2 : 0
            border.color: Theme.ink
        }
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(14)
                height: width
                path: Icons.play
                filled: true
                color: Theme.accentText
            }
        }
    }
    PlainLabel {
        id: says

        anchors.verticalCenter: parent.verticalCenter
        width: root.width - (play.visible ? play.width + root.spacing : 0)
        font.pixelSize: Theme.fontBody
        wrapMode: Text.Wrap
        color: Theme.inkSoft
    }
}
