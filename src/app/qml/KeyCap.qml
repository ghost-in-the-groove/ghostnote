// SPDX-License-Identifier: AGPL-3.0-or-later
// The keys of a command drawn as a key cap, as the command palette and its
// button write them: a hint beside a name, never a control. `night` on the
// command bar.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    /// The keys, as the platform writes them ("Ctrl+E", "⌘E").
    property string keys: ""
    /// On the command bar, dark in every theme.
    property bool night: false
    /// The room on each side of the keys.
    readonly property real margin: 5

    implicitWidth: label.implicitWidth + 2 * margin
    implicitHeight: 18
    radius: 4
    color: night ? Qt.alpha(Theme.pearl, 0.06) : Qt.alpha(Theme.ink, 0.04)
    border.color: night ? Theme.nightLine : Theme.line
    // What it says is in the tooltip or the accessible name of what it
    // stands beside.
    Accessible.ignored: true

    Label {
        id: label

        anchors.centerIn: parent
        text: root.keys
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: root.night ? Theme.pearlSoft : Theme.inkSoft
    }
}
