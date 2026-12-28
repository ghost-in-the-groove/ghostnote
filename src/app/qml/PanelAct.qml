// SPDX-License-Identifier: AGPL-3.0-or-later
// The command of the View menu that shows and hides a panel (ADR-0421): its
// name, its keys and whether it can be shown now are the panel's own. What it
// does goes in `onTurned`.
import QtQuick
import Ghostnote.App

MenuAct {
    required property PanelLayout layout
    required property string panel
    readonly property PanelEntry entry: layout.panel(panel)

    listed: false
    command: PanelNames.command(panel)
    text: PanelNames.title(panel)
    enabled: layout.hasSong || !entry.needsSong
    chosen: enabled && entry.open
}
