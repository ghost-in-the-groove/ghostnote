// SPDX-License-Identifier: AGPL-3.0-or-later
// The tooltip of an IconButton, made when the pointer first rests on it: the
// tip and its keys under the pointer's button, shown while it is hovered.
import QtQuick
import QtQuick.Controls

Item {
    anchors.fill: parent

    ToolTip.visible: parent.hovered && parent.tip.length > 0
    ToolTip.delay: 600
    ToolTip.text: parent.keys.length > 0 ? parent.tip + " (" + parent.keys + ")" : parent.tip
}
