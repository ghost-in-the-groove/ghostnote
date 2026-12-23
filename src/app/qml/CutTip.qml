// SPDX-License-Identifier: AGPL-3.0-or-later
// What a PlainLabel holds while it is cut: a tip with its whole text, shown
// while the pointer rests on it or it has the keyboard.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    readonly property PlainLabel label: root.parent as PlainLabel

    objectName: "cutTip"
    anchors.fill: parent

    // It does not block: a control the label is part of stays hovered.
    HoverHandler {
        id: hover
    }

    // A label that stops telling drops this item, which is there until the
    // event loop gets to it.
    ToolTip.visible: (root.label?.truncated ?? false) && root.label.tells
                     && (hover.hovered || root.label.activeFocus)
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: root.label?.text ?? ""
}
