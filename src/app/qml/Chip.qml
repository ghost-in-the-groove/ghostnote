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
    /// On a tool bar, which is dark in every theme.
    property bool onNight: false
    property string tip
    /// The text's size and the room each side of it, for a row of chips that
    /// has little room.
    property int fontSize: Theme.fontBody
    property int sidePadding: 10
    /// Words wider than the chip take a second line, for a chip held to a
    /// column.
    property bool wraps: false

    implicitHeight: wraps && label.implicitWidth > width ? Math.ceil(2.7 * fontSize) + 8 : 26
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

        tells: root.tip.length === 0
        text: root.text
        font.pixelSize: root.fontSize
        elide: Text.ElideRight
        wrapMode: root.wraps ? Text.Wrap : Text.NoWrap
        maximumLineCount: 2
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: root.onNight ? (root.on ? Theme.night : Theme.pearl)
                            : (root.on ? Theme.accentInk : Theme.ink)
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.pressed ? (root.onNight ? Theme.nightPressed : Theme.pressed)
             : root.on ? (root.onNight ? Theme.lilac : Theme.accentWash)
             : root.hovered ? (root.onNight ? Theme.nightHover : Theme.hover) : "transparent"
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? (root.onNight ? Theme.pearl : Theme.accentInk)
                    : root.on ? Qt.alpha(Theme.accentInk, 0.5)
                    : root.onNight ? Theme.nightLine : Theme.line
    }

    ToolTip.visible: hovered && tip.length > 0
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: tip
}
