// SPDX-License-Identifier: AGPL-3.0-or-later
// What can be done with a panel (ADR-0421): show or hide it, dock it at
// another edge, take it into a window of its own or put it back, and put every
// panel back where it starts. Its submenu in View > Panels has all of it; its
// rail button's menu and its tab's leave out what a drag does (ADR-0501).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    property PanelLayout layout: null
    /// The panel it acts on, by name.
    property string panel
    readonly property PanelEntry entry: layout && panel.length > 0 ? layout.panel(panel) : null
    /// It ends with Put every panel back (a rail button's menu); View >
    /// Panels has that once, after every panel's menu.
    property bool offersReset: true
    /// Asked for on the panel, whose button or tab a drag moves and whose edge
    /// it sizes: without what a drag does.
    property bool brief: false
    /// The lower panel spans the window, and takes all its height.
    property bool wide: false
    property bool tall: false
    readonly property bool lower: brief && PanelNames.isLower(panel)
    readonly property bool underScore: lower && entry !== null && !entry.detached && entry.place === "bottom"

    signal widePicked(bool wide)
    signal tallPicked(bool tall)
    signal settingsRequested

    title: PanelNames.title(panel)
    previewChoices: !brief
    previewIcon: Icons.panelLeft

    AppMenuItem {
        objectName: "panelMenuShow"
        shown: !root.brief
        text: root.entry && root.entry.open ? qsTr("Hide") : qsTr("Show")
        enabled: root.entry !== null
        onTriggered: root.layout.toggle(root.panel)
    }
    AppMenuSeparator {
        visible: !root.brief
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuLeft"
        shown: !root.brief
        text: PanelNames.placeTitle("left")
        chosen: root.entry !== null && root.entry.place === "left"
        onTriggered: root.layout.moveTo(root.panel, "left")
    }
    AppMenuItem {
        objectName: "panelMenuRight"
        shown: !root.brief
        previewIcon: Icons.panelRight
        text: PanelNames.placeTitle("right")
        chosen: root.entry !== null && root.entry.place === "right"
        onTriggered: root.layout.moveTo(root.panel, "right")
    }
    AppMenuItem {
        objectName: "panelMenuBottom"
        shown: !root.brief
        previewIcon: Icons.panelBottom
        text: PanelNames.placeTitle("bottom")
        chosen: root.entry !== null && root.entry.place === "bottom"
        onTriggered: root.layout.moveTo(root.panel, "bottom")
    }
    AppMenuSeparator {
        visible: !root.brief
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuWindow"
        text: root.brief && root.entry?.detached ? qsTr("Back to the main window") : qsTr("In a window of its own")
        previewIcon: Icons.popOut
        iconPath: Icons.popOut
        chosen: !root.brief && root.entry !== null && root.entry.detached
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
    AppMenuSeparator {
        visible: root.offersReset || root.lower
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuReset"
        shown: root.offersReset && !root.lower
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
