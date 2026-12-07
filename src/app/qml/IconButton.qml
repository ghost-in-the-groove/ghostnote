// SPDX-License-Identifier: AGPL-3.0-or-later
// A flat tool button showing an Icon, with a tooltip that names its keys as
// the platform writes them. Checked, it shows in the accent; on the command
// bar it takes the bar's colours.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

ToolButton {
    id: root

    property string iconPath
    property string tip
    /// The keys that do the same as the platform writes them ("Ctrl+O" on
    /// Windows and Linux, the Command sign and an O on macOS), shown after
    /// the tip; empty for none. A command's come from the key map:
    /// `KeyMap.labels["file.open"]` (ADR-0202).
    property string keys
    /// On the command bar, which is dark in every theme.
    property bool nightBar: false
    /// Tints the icon with dangerInk on hover for destructive actions.
    property bool danger: false

    readonly property color ink: nightBar ? Theme.pearl : Theme.ink
    readonly property color lit: nightBar ? Theme.lilac : Theme.accentInk

    display: AbstractButton.IconOnly
    hoverEnabled: true
    // Tab reaches it (ADR-0235); a click leaves the keyboard where it was,
    // with the score when it typed there.
    focusPolicy: Qt.TabFocus
    implicitWidth: Theme.tool
    implicitHeight: Theme.tool
    padding: (Theme.tool - Theme.icon) / 2
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0

    background: Rectangle {
        radius: Theme.radiusSmall
        color: !root.enabled ? "transparent"
                             : root.down ? (root.nightBar ? Theme.nightPressed : Theme.pressed)
                                         : root.checked ? Qt.alpha(root.lit, root.nightBar ? 0.22 : 0.15)
                                                        : root.hovered ? (root.nightBar ? Theme.nightHover
                                                                                        : Theme.hover)
                                                                       : "transparent"
        border.width: root.visualFocus ? 2 : root.checked ? 1 : 0
        border.color: root.visualFocus ? root.lit : Qt.alpha(root.lit, 0.55)
    }

    contentItem: Icon {
        path: root.iconPath
        color: root.danger && root.hovered && root.enabled ? Theme.dangerInk
               : root.checked ? root.lit : root.ink
        opacity: root.enabled ? 1.0 : 0.38
    }

    ToolTip.visible: hovered && tip.length > 0
    ToolTip.delay: 600
    ToolTip.text: keys.length > 0 ? qsTr("%1 (%2)").arg(tip).arg(keys) : tip
    Accessible.name: tip
}
