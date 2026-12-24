// SPDX-License-Identifier: AGPL-3.0-or-later
// What can be done with a panel (ADR-0421): show or hide it, dock it at
// another edge, take it into a window of its own or put it back, and put every
// panel back where it starts. Its rail button's menu, its tab's in the lower
// panel, where the choices are drawn (ADR-0488), and its submenu in View >
// Panels.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    property PanelLayout layout: null
    /// The panel it acts on, by name.
    property string panel
    /// What it is called where the menu was asked for.
    property string called: PanelNames.title(panel)
    readonly property PanelEntry entry: layout && panel.length > 0 ? layout.panel(panel) : null
    /// It ends with Put every panel back (a rail button's menu); View >
    /// Panels has that once, after every panel's menu.
    property bool offersReset: true
    /// The places are drawn side by side, not a row each.
    property bool drawn: false
    /// The heights of the panel under the score, drawn too, and the one it has;
    /// none for a panel that is not there.
    property var heights: []
    property int chosenHeight: -1
    /// The lower panel spans the window.
    property bool wide: false
    readonly property bool underScore: drawn && heights.length > 0 && entry !== null && !entry.detached
                                       && entry.place === "bottom" && PanelNames.isLower(panel)

    signal heightPicked(int index)
    signal widePicked(bool wide)
    signal settingsRequested

    title: PanelNames.title(panel)
    previewChoices: !drawn
    previewIcon: Icons.panelLeft

    MenuTiles {
        readonly property var places: ["bottom", "left", "right"]

        objectName: "panelMenuPlaces"
        shown: root.drawn
        title: qsTr("Move “%1”").arg(root.called)
        tiles: [{ name: qsTr("Bottom"), part: Icons.windowFoot(7) }, { name: qsTr("Left"), part: Icons.windowLeft },
                { name: qsTr("Right"), part: Icons.windowRight }, { name: qsTr("Window"), icon: Icons.popOut }]
        current: !root.entry ? -1 : root.entry.detached ? 3 : places.indexOf(root.entry.place)
        onPicked: index => {
            if (index === current)
                return;
            if (index === 3) {
                root.layout.detach(root.panel);
                return;
            }
            const away = root.entry.detached;
            root.layout.moveTo(root.panel, places[index]);
            if (away)
                root.layout.dock(root.panel);
        }
    }
    MenuTiles {
        objectName: "panelMenuHeights"
        shown: root.underScore
        title: qsTr("Height")
        tiles: root.heights
        current: root.chosenHeight
        onPicked: index => root.heightPicked(index)
    }
    AppMenuSeparator {
        visible: root.drawn
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuWide"
        shown: root.underScore
        text: qsTr("Across the whole window")
        chosen: root.wide
        onTriggered: root.widePicked(!root.wide)
    }
    AppMenuItem {
        objectName: "panelMenuShow"
        shown: !root.drawn
        text: root.entry && root.entry.open ? qsTr("Hide") : qsTr("Show")
        enabled: root.entry !== null
        onTriggered: root.layout.toggle(root.panel)
    }
    AppMenuSeparator {
        visible: !root.drawn
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuLeft"
        shown: !root.drawn
        text: PanelNames.placeTitle("left")
        chosen: root.entry !== null && root.entry.place === "left"
        onTriggered: root.layout.moveTo(root.panel, "left")
    }
    AppMenuItem {
        objectName: "panelMenuRight"
        shown: !root.drawn
        previewIcon: Icons.panelRight
        text: PanelNames.placeTitle("right")
        chosen: root.entry !== null && root.entry.place === "right"
        onTriggered: root.layout.moveTo(root.panel, "right")
    }
    AppMenuItem {
        objectName: "panelMenuBottom"
        shown: !root.drawn
        previewIcon: Icons.panelBottom
        text: PanelNames.placeTitle("bottom")
        chosen: root.entry !== null && root.entry.place === "bottom"
        onTriggered: root.layout.moveTo(root.panel, "bottom")
    }
    AppMenuSeparator {
        visible: !root.drawn
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuWindow"
        shown: !root.drawn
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
        visible: root.offersReset && !root.drawn
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuReset"
        shown: root.offersReset
        text: qsTr("Put every panel back")
        onTriggered: root.layout.reset()
    }
    AppMenuItem {
        objectName: "panelMenuSettings"
        shown: root.drawn && PanelNames.isLower(root.panel)
        text: qsTr("Panel settings…")
        iconPath: Icons.gear
        onTriggered: root.settingsRequested()
    }
    AppMenuSeparator {
        visible: root.drawn
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "panelMenuClose"
        shown: root.drawn
        text: root.entry && root.entry.open ? qsTr("Close the panel") : qsTr("Show the panel")
        iconPath: root.entry && root.entry.open ? Icons.close : ""
        onTriggered: root.layout.toggle(root.panel)
    }
}
