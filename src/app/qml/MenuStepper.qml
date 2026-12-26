// SPDX-License-Identifier: AGPL-3.0-or-later
// A row that takes a value up and down in steps with its menu open (ADR-0502):
// Left and Right step, and the value goes back to its own with a click or
// Enter. The items that do each step keep their keys and their place in the
// palette.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuAct {
    id: root

    /// The items that take it down, up and back.
    required property MenuAct less
    required property MenuAct more
    property MenuAct back: null

    function step(item: MenuAct) {
        if (item?.enabled)
            item.turned();
    }

    draws: true
    implicitWidth: Theme.scaled(300)
    rightPadding: 12
    Accessible.name: text + ": " + value
    onTurned: step(back)
    Keys.onLeftPressed: step(less)
    Keys.onRightPressed: step(more)

    component Step: AbstractButton {
        id: button

        property MenuAct item: null
        property string sign

        width: Theme.scaled(26)
        height: Theme.scaled(24)
        enabled: root.enabled && item?.enabled === true
        opacity: enabled ? 1 : 0.4
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        autoRepeat: true
        Accessible.ignored: true
        onClicked: root.step(item)
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            radius: 5
            color: button.hovered || button.pressed ? Theme.accentWash : Theme.hover
        }
        contentItem: Icon {
            path: button.sign
            color: button.hovered ? Theme.accentInk : Theme.ink
        }
    }

    contentItem: Item {
        opacity: root.enabled ? 1 : 0.6

        PlainLabel {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, steps.x - 6)
            tells: root.enabled
            text: root.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
            color: root.ink
        }
        Row {
            id: steps

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            Step {
                objectName: "stepLess"
                item: root.less
                sign: Icons.minus
            }
            AbstractButton {
                id: now

                objectName: "stepValue"
                width: Theme.scaled(60)
                height: Theme.scaled(24)
                enabled: root.enabled && root.back?.enabled === true
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                Accessible.ignored: true
                onClicked: root.step(root.back)
                background: Rectangle {
                    radius: 5
                    color: now.hovered ? Theme.hover : "transparent"
                }
                contentItem: PlainLabel {
                    tells: false
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: root.value
                    font.pixelSize: Theme.fontBody
                    // A value of its own to go back to shows as chosen.
                    font.weight: now.enabled ? Font.DemiBold : Font.Normal
                    color: now.enabled ? Theme.accentInk : Theme.ink
                }
            }
            Step {
                objectName: "stepMore"
                item: root.more
                sign: Icons.plus
            }
        }
    }
}
