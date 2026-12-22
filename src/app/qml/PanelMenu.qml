// SPDX-License-Identifier: AGPL-3.0-or-later
// What can be done with a panel (ADR-0421): show or hide it, dock it at
// another edge, take it into a window of its own or put it back, and put every
// panel back where it starts. Its rail button's menu, and its submenu in
// View > Panels.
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

    title: PanelNames.title(panel)
    previewChoices: true
    previewIcon: Icons.panelLeft

    AppMenuItem {
        objectName: "panelMenuShow"
        text: root.entry && root.entry.open ? qsTr("Hide") : qsTr("Show")
        enabled: root.entry !== null
        onTriggered: root.layout.toggle(root.panel)
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "panelMenuLeft"
        text: PanelNames.placeTitle("left")
        chosen: root.entry !== null && root.entry.place === "left"
        onTriggered: root.layout.moveTo(root.panel, "left")
    }
    AppMenuItem {
        objectName: "panelMenuRight"
        previewIcon: Icons.panelRight
        text: PanelNames.placeTitle("right")
        chosen: root.entry !== null && root.entry.place === "right"
        onTriggered: root.layout.moveTo(root.panel, "right")
    }
    AppMenuItem {
        objectName: "panelMenuBottom"
        previewIcon: Icons.panelBottom
        text: PanelNames.placeTitle("bottom")
        chosen: root.entry !== null && root.entry.place === "bottom"
        onTriggered: root.layout.moveTo(root.panel, "bottom")
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "panelMenuWindow"
        text: qsTr("In a window of its own")
        previewIcon: Icons.popOut
        iconPath: Icons.popOut
        chosen: root.entry !== null && root.entry.detached
        onTriggered: {
            if (root.entry.detached)
                root.layout.dock(root.panel);
            else
                root.layout.detach(root.panel);
        }
    }
    AppMenuSeparator {
        visible: root.offersReset
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuReset"
        shown: root.offersReset
        text: qsTr("Put every panel back")
        onTriggered: root.layout.reset()
    }
}
