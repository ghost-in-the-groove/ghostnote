// SPDX-License-Identifier: AGPL-3.0-or-later
// A narrow vertical rail along the left or right edge of the workspace
// (ADR-0421): at its top a button for each panel docked at that edge, in
// their order, and at the bottom of the right one a button for each panel
// docked under the score, but those whose tab is there to click (ADR-0488). A
// button shows and hides its panel and is lit while
// it shows, with a dot while the panel is in a window of its own, which a
// click puts back at its edge; its menu
// (right click, the menu key) docks it elsewhere or takes it into a window,
// and dragged, it goes where it is dropped.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    /// Which edge of the workspace the rail hugs: "left" or "right".
    property string side: "right"
    property PanelLayout layout: null
    /// The edge whose panels it holds at its top.
    property PanelPlace place: null
    /// The edge whose panels it holds at its bottom, if any.
    property PanelPlace lowerPlace: null
    /// The lower panel's tabs are on screen there.
    property bool lowerTabs: false
    /// Whether there is a song: without one only the tuner's button shows.
    property bool hasScore: false
    /// How many of the song's tracks the score shows, for the tip of theirs.
    property int tracksSeen: 0
    property int tracks: 0
    /// The panel being dragged over the rail, and where it would go: the
    /// part (0 the top, 1 the bottom) and the place in it; -1 for none.
    property string dragged
    property int dropPart: -1
    property real dropY: 0

    /// A button was clicked: its panel shows or hides, or comes back from its
    /// window.
    signal toggleRequested(string panel)
    /// A button is being dragged; the pointer is at `scenePoint`.
    signal dragMoved(string panel, point scenePoint)
    /// A button was dropped at `scenePoint`.
    signal dropped(string panel, point scenePoint)
    /// A button's menu was asked for.
    signal menuRequested(string panel, Item button)

    implicitWidth: 36
    color: Theme.bar

    /// Where a panel dropped at `scenePoint` goes: `{place, index}` (the
    /// index among the edge's other panels, -1 for the end), or null when the
    /// point is not on the rail. A little beside it counts.
    function dropAt(panel: string, scenePoint: point): var {
        if (!visible || !layout)
            return null;
        const at = mapFromItem(null, scenePoint.x, scenePoint.y);
        const slack = 24;
        if (at.x < -slack || at.x > width + slack || at.y < 0 || at.y > height)
            return null;
        const lower = lowerPlace !== null && at.y > height / 2;
        const target = lower ? lowerPlace : place;
        const column = lower ? bottomColumn : topColumn;
        if (!target)
            return null;
        const others = target.panels.filter(name => name !== panel);
        let before = "";
        for (let i = 0; i < column.children.length; ++i) {
            const button = column.children[i];
            if (!button.visible || button.panelName === undefined || button.panelName === panel)
                continue;
            const centre = button.mapToItem(root, 0, button.height / 2).y;
            if (centre > at.y) {
                before = button.panelName;
                break;
            }
        }
        return {
            place: target.name,
            index: before.length > 0 ? others.indexOf(before) : -1,
            part: lower ? 1 : 0,
            y: before.length > 0 ? beforeY(column, before) : columnEnd(column, lower)
        };
    }

    /// Marks where `panel` would go if dropped at `scenePoint`, or nothing.
    function showDrop(panel: string, scenePoint: point) {
        dragged = panel;
        const drop = dropAt(panel, scenePoint);
        dropPart = drop ? drop.part : -1;
        dropY = drop ? drop.y : 0;
    }

    function clearDrop() {
        dragged = "";
        dropPart = -1;
    }

    function beforeY(column: Item, name: string): real {
        for (let i = 0; i < column.children.length; ++i) {
            const button = column.children[i];
            if (button.panelName === name)
                return button.mapToItem(root, 0, 0).y - column.spacing / 2;
        }
        return 0;
    }

    /// Under the last button of `column` but the dragged one; where the
    /// column starts while it has none.
    function columnEnd(column: Item, lower: bool): real {
        let end = -1;
        for (let i = 0; i < column.children.length; ++i) {
            const button = column.children[i];
            if (button.visible && button.panelName !== undefined && button.panelName !== dragged)
                end = Math.max(end, button.mapToItem(root, 0, button.height).y + column.spacing / 2);
        }
        if (end >= 0)
            return end;
        return lower ? column.mapToItem(root, 0, column.height).y : column.mapToItem(root, 0, 0).y;
    }

    // A button for a panel. Named after the panel for the smoke test and the
    // accessibility walk (`effectsRailButton` and the others it had before).
    component RailButton: IconButton {
        id: button

        required property string modelData
        readonly property string panelName: modelData
        readonly property PanelEntry entry: root.layout ? root.layout.panel(modelData) : null
        property point lastPoint

        objectName: ({
                "note-effects": "effectsRailButton",
                "sight": "sightRailButton",
                "song": "songPaneRailButton",
                "track": "trackPaneRailButton",
                "tuner": "tunerRailButton",
                "tracks": "tracksRailButton",
                "piano-roll": "pianoRollRailButton",
                "instrument": "instrumentRailButton",
                "rig": "rigRailButton",
                "effects": "effectChainRailButton"
            })[modelData] ?? ""
        visible: (modelData === "tuner" || root.hasScore)
                 && !(root.lowerTabs && PanelNames.isLower(modelData) && entry?.place === "bottom" && !entry.detached)
        implicitWidth: Theme.toolSmall
        implicitHeight: Theme.toolSmall
        padding: 4
        readonly property string kind: PanelNames.kind(modelData)
        iconPath: kind ? "" : PanelNames.icon(modelData)
        tip: entry && entry.detached ? qsTr("%1 (in a window of its own)").arg(PanelNames.title(modelData))
             : modelData === "sight" && root.tracks > 0
               ? qsTr("Tracks in view: %1 of %2").arg(root.tracksSeen).arg(root.tracks)
               : PanelNames.title(modelData)
        keys: KeyMap.labels[PanelNames.command(modelData)] ?? ""
        checked: entry !== null && entry.open
        opacity: root.dragged === modelData ? 0.4 : 1.0
        Accessible.name: PanelNames.title(modelData)
        onClicked: root.toggleRequested(modelData)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Menu
                    || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                root.menuRequested(button.modelData, button);
                event.accepted = true;
            }
        }

        TabIcon {
            anchors.centerIn: parent
            visible: button.kind.length > 0
            kind: button.kind
            color: Theme.ink
            lit: button.checked ? Theme.accentInk : Theme.ink
        }

        // In a window of its own: a dot at the corner away from the score.
        Rectangle {
            anchors.top: parent.top
            anchors.topMargin: 2
            anchors.right: root.side === "right" ? parent.right : undefined
            anchors.left: root.side === "left" ? parent.left : undefined
            anchors.rightMargin: 2
            anchors.leftMargin: 2
            width: 6
            height: 6
            radius: 3
            color: Theme.accentInk
            visible: button.entry !== null && button.entry.detached
        }

        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: root.menuRequested(button.modelData, button)
        }
        DragHandler {
            id: drag

            target: null
            onCentroidChanged: {
                if (active) {
                    button.lastPoint = centroid.scenePosition;
                    root.dragMoved(button.modelData, button.lastPoint);
                }
            }
            onActiveChanged: {
                if (!active)
                    root.dropped(button.modelData, button.lastPoint);
            }
        }
    }

    Rectangle {
        id: edge

        width: 1
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: root.side === "right" ? parent.left : undefined
        anchors.right: root.side === "left" ? parent.right : undefined
        color: Theme.line
    }

    Item {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: root.side === "right" ? edge.right : parent.left
        anchors.right: root.side === "left" ? edge.left : parent.right

        // Where a dragged panel would go.
        Rectangle {
            visible: root.dropPart >= 0
            x: 4
            width: parent.width - 8
            height: 2
            radius: 1
            y: root.dropY - 1
            color: Theme.accentInk
        }

        Column {
            id: topColumn

            anchors.top: parent.top
            anchors.topMargin: 8
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 4

            Repeater {
                model: root.place ? root.place.panels : []

                delegate: RailButton {}
            }
        }

        Column {
            id: bottomColumn

            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 4

            Repeater {
                model: root.lowerPlace ? root.lowerPlace.panels : []

                delegate: RailButton {}
            }
        }
    }
}
