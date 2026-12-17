// SPDX-License-Identifier: AGPL-3.0-or-later
// The light of a block, or of the rig's input, that clipped (ADR-0441, section
// 8): it stays lit until clicked, as the meters' peaks do, and its tip says what
// went past full scale. A pointer's door only: the keyboard clears every light
// with Sound > Rig > Clear the clip lights.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    /// What the tip says.
    property string tip

    /// The light was clicked.
    signal cleared

    implicitWidth: 18
    implicitHeight: 18
    Accessible.ignored: true

    Rectangle {
        anchors.centerIn: parent
        width: 9
        height: 9
        radius: 4.5
        color: Theme.danger
        border.width: hover.hovered ? 2 : 0
        border.color: Theme.dangerInk
        Accessible.ignored: true
    }
    TapHandler {
        onTapped: root.cleared()
    }
    HoverHandler {
        id: hover

        cursorShape: Qt.PointingHandCursor
    }
    ToolTip.visible: hover.hovered && root.tip.length > 0
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: root.tip
}
