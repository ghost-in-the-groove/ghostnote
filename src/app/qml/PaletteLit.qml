// SPDX-License-Identifier: AGPL-3.0-or-later
// What is under a small button of the side panel: washed and outlined in the
// accent while the note has it.
import QtQuick
import Ghostnote.App

Rectangle {
    property bool lit: false
    property bool hovered: false
    property bool focused: false

    radius: Theme.radiusSmall
    color: lit ? Qt.alpha(Theme.accentInk, 0.15) : hovered ? Theme.hover : "transparent"
    border.width: focused ? 2 : lit ? 1 : 0
    border.color: focused ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.55)
}
