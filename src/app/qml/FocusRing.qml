// SPDX-License-Identifier: AGPL-3.0-or-later
// Drawn round an item that Tab reached and that has no ring of its own.
import QtQuick
import Ghostnote.App

Rectangle {
    anchors.fill: parent
    visible: parent?.["visualFocus"] ?? false
    color: "transparent"
    border.width: 2
    border.color: Theme.accentInk
}
