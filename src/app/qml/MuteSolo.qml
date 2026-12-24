// SPDX-License-Identifier: AGPL-3.0-or-later
// The mute and the solo of a track's row: one button in two halves.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Row {
    id: root

    required property TrackHand hand
    required property var info
    /// What the names of its parts begin with.
    property string prefix: "track"
    property real half: Theme.scaled(23)
    property real tall: Theme.scaled(22)

    spacing: 1

    component Half: AbstractButton {
        id: button

        property string tip
        property color tint
        property bool first: false

        implicitWidth: root.half
        implicitHeight: root.tall
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.CheckBox
        Accessible.name: tip
        Accessible.checked: checked
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip
        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        background: Rectangle {
            topLeftRadius: button.first ? Theme.radiusSmall : 0
            bottomLeftRadius: topLeftRadius
            topRightRadius: button.first ? 0 : Theme.radiusSmall
            bottomRightRadius: topRightRadius
            color: button.checked ? button.tint : button.hovered ? Theme.pressed : Theme.hover
            border.width: button.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: Label {
            text: button.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
            color: button.checked ? Theme.tintText : button.hovered ? Theme.ink : Theme.inkSoft
        }
    }

    Half {
        objectName: root.prefix + "MuteButton"
        first: true
        text: qsTr("M", "mute")
        tip: qsTr("Mute")
        checked: root.info.mute === true
        tint: Theme.danger
        onClicked: root.hand.toggle("mute")
    }
    Half {
        objectName: root.prefix + "SoloButton"
        text: qsTr("S", "solo")
        tip: qsTr("Solo")
        checked: root.info.solo === true
        tint: Theme.solo
        onClicked: root.hand.toggle("solo")
    }
}
