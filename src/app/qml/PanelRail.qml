// SPDX-License-Identifier: AGPL-3.0-or-later
// A narrow vertical rail along the left or right edge of the workspace, holding
// panel toggle icons aligned with the edge where their panel opens.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    /// Which edge of the workspace the rail hugs: "left" or "right".
    property string side: "right"
    /// Tools aligned to the top of the rail; kept first for Tab order.
    default property alias topTools: topColumn.data
    /// Tools aligned to the bottom of the rail (e.g. lower panel views).
    property alias bottomTools: bottomColumn.data

    implicitWidth: 36
    color: Theme.bar

    Rectangle {
        id: edge

        width: 1
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: root.side === "right" ? parent.left : undefined
        anchors.right: root.side === "left" ? parent.right : undefined
        color: Theme.line
    }

    Item {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: root.side === "right" ? edge.right : parent.left
        anchors.right: root.side === "left" ? edge.left : parent.right

        Column {
            id: topColumn

            anchors.top: parent.top
            anchors.topMargin: 8
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 4
        }

        Column {
            id: bottomColumn

            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 4
        }
    }
}
