// SPDX-License-Identifier: AGPL-3.0-or-later
// The track the lower panel shows, in its colour (ADR-0488): its icon and name
// open the list, and the arrows and the wheel go to the one beside it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    property string name
    property string path
    property bool solid: true
    property color hue: Theme.accent
    /// Only the icon: no name and no arrows.
    property bool squeezed: false
    property bool opened: false

    readonly property real least: Theme.scaled(42)
    readonly property real nameRoom: Math.min(Theme.scaled(150), Math.ceil(ruler.advanceWidth) + 1)
    readonly property real wide: Theme.scaled(48) + nameRoom + 2 * Theme.scaled(18)

    signal stepped(int delta)
    signal listRequested
    signal iconRequested

    implicitWidth: squeezed ? least : wide
    implicitHeight: Theme.toolSmall
    radius: 8
    color: Qt.alpha(hue, 0.2)

    TextMetrics {
        id: ruler

        font.family: label.font.family
        font.pixelSize: Theme.fontSmall
        text: root.name
    }
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse
        onWheel: event => root.stepped(event.angleDelta.y > 0 ? -1 : 1)
    }

    component Part: AbstractButton {
        id: part

        property string tip

        height: root.height
        padding: 0
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.name: tip
        ToolTip.visible: hovered && !root.opened
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip
        background: Rectangle {
            radius: 8
            color: part.pressed || (part.checked && !part.hovered) ? Qt.alpha(root.hue, 0.34)
                 : part.hovered ? Qt.alpha(root.hue, 0.26) : "transparent"
            border.width: part.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }
    component Arrow: Part {
        id: arrow

        required property string path

        visible: !root.squeezed
        width: Theme.scaled(18)
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(12)
                height: width
                lineWidth: 2.4
                path: arrow.path
                color: Theme.inkSoft
            }
        }
    }

    Arrow {
        objectName: "lowerPreviousTrack"
        path: Icons.chevronLeft
        tip: qsTr("Previous track")
        onClicked: root.stepped(-1)
    }
    Part {
        id: current

        objectName: "lowerTrack"
        x: root.squeezed ? 0 : Theme.scaled(18)
        width: root.squeezed ? root.width : root.width - 2 * Theme.scaled(18)
        checked: root.opened
        tip: qsTr("Track: %1").arg(root.name)
        onClicked: root.listRequested()
        Keys.onMenuPressed: root.iconRequested()

        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: root.iconRequested()
        }

        contentItem: Item {
            Icon {
                x: Theme.scaled(4)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(20)
                height: width
                path: root.path
                solid: root.solid
                color: Qt.tint(root.hue, Qt.alpha(Theme.ink, 0.3))
            }
            PlainLabel {
                id: label

                visible: !root.squeezed
                x: Theme.scaled(30)
                width: root.nameRoom
                anchors.verticalCenter: parent.verticalCenter
                tells: false
                text: root.name
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                color: Theme.ink
            }
            Icon {
                anchors.right: parent.right
                anchors.rightMargin: Theme.scaled(3)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(12)
                height: width
                lineWidth: 2.4
                path: Icons.chevronDown
                color: Theme.inkSoft
            }
        }
    }
    Arrow {
        objectName: "lowerNextTrack"
        x: root.width - width
        path: Icons.chevronRight
        tip: qsTr("Next track")
        onClicked: root.stepped(1)
    }
}
