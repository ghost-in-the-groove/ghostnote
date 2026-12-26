// SPDX-License-Identifier: AGPL-3.0-or-later
// The track being worked on, in its colour (ADR-0488, ADR-0500), on the tool row
// and in the lower panel: its icon and name open the list, and the arrows and
// the wheel go to the one beside it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    property string name
    /// The names it may come to show. It is as wide as the widest needs, so
    /// that the arrows stay under the pointer from one to the next.
    property var names: []
    property string path
    property bool solid: true
    property color hue: Theme.accent
    /// Only the icon: no name and no arrows.
    property bool squeezed: false
    property bool opened: false
    /// On the command bar's rows, which are dark in every theme.
    property bool night: false
    /// What the names of its parts start with.
    property string part: "lower"

    readonly property color ink: night ? Theme.pearl : Theme.ink
    readonly property color inkSoft: night ? Theme.pearlSoft : Theme.inkSoft
    readonly property real arrow: Theme.scaled(night ? 24 : 18)
    readonly property real least: Theme.scaled(42)
    readonly property real nameRoom: Math.min(Theme.scaled(150), Math.ceil([name, ...names].reduce(
        (widest, each) => Math.max(widest, ruler.advanceWidth(each)), 0)) + 1)
    readonly property real wide: Theme.scaled(48) + nameRoom + 2 * arrow

    signal stepped(int delta)
    signal listRequested
    signal iconRequested

    implicitWidth: squeezed ? least : wide
    implicitHeight: Theme.toolSmall
    radius: 8
    color: Qt.alpha(hue, night ? 0.34 : 0.2)

    FontMetrics {
        id: ruler

        font: label.font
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
            border.color: root.night ? Theme.lilac : Theme.accentInk
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }
    component Arrow: Part {
        id: arrow

        required property string path

        visible: !root.squeezed
        width: root.arrow
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(12)
                height: width
                lineWidth: 2.4
                path: arrow.path
                color: root.inkSoft
            }
        }
    }

    Arrow {
        objectName: root.part + "PreviousTrack"
        path: Icons.chevronLeft
        tip: qsTr("Previous track")
        onClicked: root.stepped(-1)
    }
    Part {
        id: current

        objectName: root.part + "Track"
        x: root.squeezed ? 0 : root.arrow
        width: root.squeezed ? root.width : root.width - 2 * root.arrow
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
                color: Qt.tint(root.hue, Qt.alpha(root.ink, root.night ? 0.38 : 0.3))
            }
            PlainLabel {
                id: label

                visible: !root.squeezed
                x: Theme.scaled(30)
                width: Math.min(root.nameRoom, parent.width - Theme.scaled(48))
                anchors.verticalCenter: parent.verticalCenter
                tells: false
                text: root.name
                elide: Text.ElideRight
                font.pixelSize: root.night ? Theme.fontBody : Theme.fontSmall
                font.weight: root.night ? Font.DemiBold : Font.Normal
                color: root.ink
            }
            Icon {
                anchors.right: parent.right
                anchors.rightMargin: Theme.scaled(3)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(12)
                height: width
                lineWidth: 2.4
                path: Icons.chevronDown
                color: root.inkSoft
            }
        }
    }
    Arrow {
        objectName: root.part + "NextTrack"
        x: root.width - width
        path: Icons.chevronRight
        tip: qsTr("Next track")
        onClicked: root.stepped(1)
    }
}
