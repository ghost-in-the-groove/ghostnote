// SPDX-License-Identifier: AGPL-3.0-or-later
// A choice that is on or off, in a panel: its name, what it does under it, and
// a switch at the end. The whole row turns it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    property string explained
    property bool on: false

    signal turned(bool on)

    implicitHeight: contentItem.implicitHeight + 2 * Theme.scaled(4)
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
    Accessible.description: explained
    Accessible.checkable: true
    Accessible.checked: on
    onClicked: turned(!on)
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.down ? Theme.pressed : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accentInk
    }
    contentItem: Item {
        implicitHeight: words.implicitHeight

        Column {
            id: words

            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - track.width - Theme.scaled(10)
            spacing: 2

            PlainLabel {
                width: parent.width
                text: root.text
                font.pixelSize: Theme.fontBody
                color: Theme.ink
                wrapMode: Text.Wrap
            }
            PlainLabel {
                width: parent.width
                visible: text.length > 0
                text: root.explained
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                wrapMode: Text.Wrap
            }
        }
        SwitchTrack {
            id: track

            anchors.verticalCenter: parent.verticalCenter
            x: parent.width - width
            on: root.on
        }
    }
}
