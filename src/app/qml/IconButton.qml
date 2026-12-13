// SPDX-License-Identifier: AGPL-3.0-or-later
// A flat tool button showing an icon, with a tooltip that names its keys as
// the platform writes them. Checked, it shows in the accent; on the command
// bar it takes the bar's colours.
//
// It is made in great numbers (a card has two, a view of an equaliser 24), so
// it is a plain AbstractButton with one object for what it shows: the
// IconSurface draws the fill, the ring and the icon, reading this button, and
// the tooltip is made the first time the pointer rests on it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    /// The icon, an SVG path on a 24 x 24 grid (Icons).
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

    /// The tooltip, once the pointer has rested here.
    property Item tipper: null

    hoverEnabled: true
    // Tab reaches it (ADR-0235); a click leaves the keyboard where it was,
    // with the score when it typed there.
    focusPolicy: Qt.TabFocus
    implicitWidth: Theme.tool
    implicitHeight: Theme.tool
    padding: (Theme.tool - Theme.icon) / 2

    background: IconSurface {
        radius: Theme.radiusSmall
    }

    onHoveredChanged: {
        if (hovered && tipper === null && tip.length > 0) {
            tipper = Qt.createComponent("IconTip.qml").createObject(root);
        }
    }

    Accessible.name: tip
}
