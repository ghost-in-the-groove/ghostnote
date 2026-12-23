// SPDX-License-Identifier: AGPL-3.0-or-later
// The tooltip of an IconButton, made when the pointer first rests on it: the
// tip and its keys under the pointer's button, shown while it is hovered.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    anchors.fill: parent

    // A button that opens a menu (its `menuOpen`) keeps its tip from covering it.
    ToolTip.visible: parent.hovered && parent.tip.length > 0 && !(parent.menuOpen ?? false)
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: KeyMap.tip(parent.tip, parent.keys)
}
