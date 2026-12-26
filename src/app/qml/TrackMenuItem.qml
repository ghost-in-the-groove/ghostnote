// SPDX-License-Identifier: AGPL-3.0-or-later
// A track in a menu (ADR-0500): its instrument on a wash of its colour, its
// name over what it is, and a sign while it is not heard.
import QtQuick
import Ghostnote.App

AppMenuItem {
    id: root

    property color hue: Theme.accentInk
    /// "6 strings · E A D G B E"; empty for a channel that is not a track.
    property string detail
    property bool heard: true

    leftPadding: Theme.scaled(8)
    implicitHeight: visible ? Theme.scaled(detail.length > 0 ? 44 : 34) : 0
    Accessible.description: heard ? detail : qsTr("%1, not heard").arg(detail)

    contentItem: Loader {
        active: root.menu?.rowsReady === true

        sourceComponent: Item {
            implicitWidth: Theme.scaled(64) + Math.max(name.implicitWidth, what.implicitWidth)

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(root.detail.length > 0 ? 30 : 24)
                height: width
                radius: Theme.radiusSmall
                color: Qt.alpha(root.hue, Theme.dark ? 0.22 : 0.14)

                Icon {
                    anchors.centerIn: parent
                    width: Theme.scaled(root.detail.length > 0 ? 20 : 16)
                    height: width
                    solid: root.iconSolid
                    path: root.iconPath
                    color: root.hue
                }
            }
            Column {
                x: Theme.scaled(40)
                width: parent.width - x - Theme.scaled(24)
                anchors.verticalCenter: parent.verticalCenter

                PlainLabel {
                    id: name

                    width: parent.width
                    text: root.text
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
                PlainLabel {
                    id: what

                    width: parent.width
                    visible: text.length > 0
                    tells: false
                    text: root.detail
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
            }
            Icon {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(16)
                height: width
                visible: !root.heard
                path: Icons.muteRecording
                color: Theme.inkSoft
            }
        }
    }
    background: Rectangle {
        radius: Theme.radiusSmall - 1
        color: root.highlighted && root.enabled ? Theme.hover : "transparent"

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            visible: root.chosen
            color: Qt.alpha(root.hue, 0.2)
        }
    }
}
