// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of an AppMenu: a check mark when it is chosen, its name, and the keys
// that do the same at the right, which the key map gives the command it names.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuItem {
    id: root

    /// The command it runs, by the name the key map knows it by
    /// ("file.open"): the window gives it its keys (ADR-0202).
    property string command
    property string disabledReason: subMenu?.disabledReason ?? ""
    Accessible.description: enabled ? "" : disabledReason
    ToolTip.visible: !enabled && disabledReason.length > 0 && reasonHover.hovered
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: disabledReason

    HoverHandler {
        id: reasonHover
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    /// The keys that do the same, as the platform writes them.
    property string keys: command.length > 0 ? (KeyMap.labels[command] ?? "") : ""
    /// Marked as the one chosen, or as on; a click does not change it by
    /// itself, as `checkable` would.
    property bool chosen: false
    /// Subtle accent dot in the gutter when not chosen (for folded lanes with
    /// points, etc.).
    property bool marked: false
    /// Optional line icon drawn in the left indicator gutter when not checked.
    property string iconPath
    /// Render iconPath as a solid filled shape when not checked.
    property bool iconSolid: false
    /// Whether it is in its menu now. Hide an item with this, not with
    /// `visible`: the command palette lists the menus' items while they are
    /// closed, when every item reads as not visible (ADR-0135).
    property bool shown: true

    readonly property color ink: Theme.ink

    visible: shown
    implicitWidth: leftPadding + name.implicitWidth + rightPadding
                   + (keys.length > 0 ? keysLabel.implicitWidth + 28 : 0)
    implicitHeight: visible ? Theme.control : 0
    Accessible.checked: chosen || checked
    leftPadding: 30
    rightPadding: subMenu ? 30 : 12
    topPadding: 0
    bottomPadding: 0
    spacing: 0

    // The check mark and the arrow are made only for the items that show
    // one: a window has some sixty items, and a shape for each adds up.
    indicator: Loader {
        readonly property bool checkedMark: root.chosen || (root.checkable && root.checked)

        x: 8
        y: (root.height - height) / 2
        width: 16
        height: 16
        active: checkedMark || root.iconPath.length > 0

        sourceComponent: Icon {
            path: active && (root.chosen || (root.checkable && root.checked)) ? Icons.check
                                                                              : root.iconPath
            solid: !(active && (root.chosen || (root.checkable && root.checked))) && root.iconSolid
            lineWidth: root.chosen || (root.checkable && root.checked) ? 2.2 : 1.7
            color: root.chosen || (root.checkable && root.checked) ? Theme.accentInk : Theme.inkSoft
            opacity: root.enabled ? 1.0 : 0.60
        }
    }

    Rectangle {
        x: 13
        y: (root.height - height) / 2
        width: 6
        height: 6
        radius: 3
        color: Theme.accent
        opacity: root.enabled ? 1.0 : 0.60
        visible: !root.chosen && !(root.checkable && root.checked)
                 && root.iconPath.length === 0 && root.marked
    }

    arrow: Loader {
        x: root.width - width - 8
        y: (root.height - height) / 2
        width: 14
        height: 14
        active: root.subMenu !== null

        sourceComponent: Icon {
            path: Icons.chevronRight
            color: Theme.inkSoft
            opacity: root.enabled ? 1.0 : 0.60
        }
    }

    contentItem: Item {
        PlainLabel {
            id: name

            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, parent.width)
            text: root.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
            color: root.ink
            opacity: root.enabled ? 1.0 : 0.60
        }
        Label {
            id: keysLabel

            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            visible: root.keys.length > 0
            text: root.keys
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            opacity: root.enabled ? 1.0 : 0.60
        }
    }

    background: Rectangle {
        radius: Theme.radiusSmall - 1
        color: root.highlighted && root.enabled ? Theme.hover : "transparent"
    }
}
