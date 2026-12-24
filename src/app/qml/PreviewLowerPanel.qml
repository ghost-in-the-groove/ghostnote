// SPDX-License-Identifier: AGPL-3.0-or-later
// A corner of the lower panel, for Settings (ADR-0488, ADR-0490): its own tabs
// and its own fold button over a few notes, in little where they do not fit.
pragma ComponentBehavior: Bound
import QtQuick
import Ghostnote.App

Item {
    id: root

    /// The tabs' style, or "" for a panel without them.
    property string tabLook
    /// The fold button's look, or "" for a panel without it.
    property string foldLook
    property list<string> kinds: ["tracks", "piano-roll"]
    /// 2 names all the tabs, 1 only the open one.
    property int names: 1
    property bool folded: false

    readonly property bool gripped: foldLook === "grip" || foldLook === "none"
    readonly property real wide: Math.max(Theme.scaled(120), tabs.width + Theme.scaled(20))
    readonly property real size: Math.min(1, width / wide)

    enabled: false
    clip: true
    Accessible.ignored: true

    Item {
        width: root.width / root.size
        height: root.height / root.size
        scale: root.size
        transformOrigin: Item.TopLeft

        Rectangle {
            id: panel

            y: root.gripped ? Theme.scaled(17) : 0
            width: parent.width
            height: parent.height - y
            topLeftRadius: 6
            topRightRadius: 6
            color: Theme.bar
        }
        Rectangle {
            y: panel.y
            width: parent.width
            height: Theme.panelRow
            topLeftRadius: 6
            topRightRadius: 6
            color: root.tabLook === "folder" ? Theme.tabWell : Theme.bar
        }
        Rectangle {
            y: panel.y + Theme.panelRow - 1
            width: parent.width
            height: 1
            color: Theme.line
        }
        Row {
            id: tabs

            x: Theme.scaled(8)
            y: panel.y
            spacing: root.tabLook === "folder" ? 0 : 2

            Repeater {
                model: root.tabLook.length > 0 ? root.kinds : []

                PanelTab {
                    required property string modelData
                    required property int index

                    kind: modelData
                    text: PanelNames.title(modelData === "fretboard" ? "instrument" : modelData)
                    look: root.tabLook
                    names: root.names
                    chosen: index === 0
                    focusPolicy: Qt.NoFocus
                    Accessible.ignored: true
                }
            }
        }
        PanelFold {
            visible: ["panel", "round", "grip"].includes(root.foldLook)
            anchors.right: grip ? undefined : parent.right
            anchors.rightMargin: Theme.scaled(10)
            anchors.horizontalCenter: grip ? parent.horizontalCenter : undefined
            y: grip ? panel.y - height + 1 : panel.y + (Theme.panelRow - height) / 2
            look: root.foldLook
            folded: root.folded
            focusPolicy: Qt.NoFocus
            Accessible.ignored: true
        }
        // With no button, the edge itself: up and down.
        Icon {
            visible: root.foldLook === "none"
            anchors.horizontalCenter: parent.horizontalCenter
            y: panel.y - height / 2
            width: Theme.scaled(24)
            height: width
            lineWidth: 2
            path: "M12 3V21M8 7L12 3L16 7M8 17L12 21L16 17"
            color: Theme.inkSoft
        }
        // What the panel shows: a few notes.
        Repeater {
            model: root.folded ? [] : [[0.06, 0.34], [0.3, 0.5], [0.12, 0.42]]

            Rectangle {
                required property var modelData
                required property int index

                x: modelData[0] * panel.width
                y: panel.y + Theme.panelRow + Theme.scaled(9 + 12 * index)
                width: modelData[1] * panel.width
                height: Theme.scaled(6)
                radius: height / 2
                color: Qt.alpha(Theme.accentInk, 0.35)
            }
        }
    }
}
