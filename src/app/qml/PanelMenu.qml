// SPDX-License-Identifier: AGPL-3.0-or-later
// What can be done with a panel from its rail button or its tab, but for what a
// drag does (ADR-0501): take it into a window of its own or put it back, and put
// every panel back where it starts. View > Place the panels has every place.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    property PanelLayout layout: null
    /// The panel it acts on, by name.
    property string panel
    readonly property PanelEntry entry: layout && panel.length > 0 ? layout.panel(panel) : null
    /// The lower panel spans the window, and takes all its height.
    property bool wide: false
    property bool tall: false
    readonly property bool lower: PanelNames.isLower(panel)
    readonly property bool underScore: lower && entry !== null && !entry.detached && entry.place === "bottom"

    signal widePicked(bool wide)
    signal tallPicked(bool tall)
    signal settingsRequested

    title: PanelNames.title(panel)

    AppMenuItem {
        objectName: "panelMenuWindow"
        text: root.entry?.detached ? qsTr("Back to the main window") : qsTr("In a window of its own")
        iconPath: Icons.popOut
        onTriggered: {
            if (root.entry.detached)
                root.layout.dock(root.panel);
            else
                root.layout.detach(root.panel);
        }
    }
    AppMenuItem {
        objectName: "panelMenuWide"
        shown: root.underScore
        text: qsTr("Across the whole window")
        iconPath: Icons.expandWidth
        turns: true
        chosen: root.wide
        onTriggered: root.widePicked(!root.wide)
    }
    AppMenuItem {
        objectName: "panelMenuTall"
        shown: root.underScore
        text: qsTr("At full height")
        iconPath: Icons.fullHeight
        keys: KeyMap.labels["view.lowerPanelFullHeight"] ?? ""
        turns: true
        chosen: root.tall
        onTriggered: root.tallPicked(!root.tall)
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "panelMenuReset"
        shown: !root.lower
        text: qsTr("Put every panel back")
        onTriggered: root.layout.reset()
    }
    AppMenuItem {
        objectName: "panelMenuSettings"
        shown: root.lower
        text: qsTr("Panel settings…")
        iconPath: Icons.gear
        onTriggered: root.settingsRequested()
    }
}
