// SPDX-License-Identifier: AGPL-3.0-or-later
// A mark that is on or off, or one of a few words to pick: washed with the
// accent while it is on.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    property bool on: false
    property string tip
    /// The text's size and the room each side of it, for a row of chips that
    /// has little room.
    property int fontSize: Theme.fontBody
    property int sidePadding: 10

    implicitHeight: 26
    implicitWidth: Math.ceil(label.implicitWidth) + 2 * sidePadding
    // Tab reaches it (ADR-0235); a click leaves the keyboard where it was.
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    opacity: enabled ? 1.0 : 0.38
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
    Accessible.checked: on

    contentItem: PlainLabel {
        id: label

        text: root.text
        font.pixelSize: root.fontSize
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: root.on ? Theme.accentInk : Theme.ink
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.pressed ? Theme.pressed : root.on ? Theme.accentWash
                                                      : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? Theme.accentInk
                                       : root.on ? Qt.alpha(Theme.accentInk, 0.5) : Theme.line
    }

    ToolTip.visible: hovered && tip.length > 0
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: tip
}
