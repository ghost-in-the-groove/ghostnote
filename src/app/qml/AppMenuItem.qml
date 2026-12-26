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
    // A proposed change. Evaluating it must not run the command.
    property string previewTitle
    property string previewDetail
    property string previewIcon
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
    /// It turns something on and off: `chosen` shows as a switch at its end, and
    /// its icon stays.
    property bool turns: false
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
    /// The row of a submenu goes by its menu's own `shown`: `visible` on a
    /// Menu opens it.
    property bool shown: subMenu?.shown ?? true

    readonly property color ink: Theme.ink

    visible: shown
    implicitWidth: leftPadding + implicitContentWidth + rightPadding
    implicitHeight: visible ? Theme.control : 0
    Accessible.checked: chosen || checked
    leftPadding: 30
    rightPadding: subMenu ? 30 : 12
    topPadding: 0
    bottomPadding: 0
    spacing: 0

    // Make the whole row together, synchronously before AppMenu fits its
    // width. The loader fills the space between the two icon gutters.
    indicator: null
    arrow: null
    contentItem: Loader {
        active: root.menu?.rowsReady === true

        sourceComponent: Item {
            id: row

            readonly property bool tick: !root.turns && (root.chosen || (root.checkable && root.checked))

            implicitWidth: name.implicitWidth + (root.keys.length > 0 ? keysLabel.implicitWidth + 28 : 0)
                           + (root.turns ? Theme.scaled(34) + 28 : 0)
            opacity: root.enabled ? 1.0 : 0.60

            Loader {
                x: 8 - root.leftPadding
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                active: row.tick || root.iconPath.length > 0

                sourceComponent: Icon {
                    path: row.tick ? Icons.check : root.iconPath
                    solid: !row.tick && root.iconSolid
                    lineWidth: row.tick ? 2.2 : 1.7
                    color: row.tick ? Theme.accentInk : Theme.inkSoft
                }
            }

            Rectangle {
                x: 13 - root.leftPadding
                anchors.verticalCenter: parent.verticalCenter
                width: 6
                height: 6
                radius: 3
                color: Theme.accent
                visible: !row.tick && root.iconPath.length === 0 && root.marked
            }

            PlainLabel {
                id: name

                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, parent.width)
                tells: root.enabled || root.disabledReason.length === 0
                text: root.text
                elide: Text.ElideRight
                font.pixelSize: Theme.fontBody
                color: root.ink
            }
            Label {
                id: keysLabel

                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                visible: root.keys.length > 0
                text: root.keys
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }

            Loader {
                active: root.turns
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter

                sourceComponent: SwitchTrack {
                    on: root.chosen
                }
            }

            Loader {
                x: parent.width + root.rightPadding - width - 8
                anchors.verticalCenter: parent.verticalCenter
                width: 14
                height: 14
                active: root.subMenu !== null

                sourceComponent: Icon {
                    path: Icons.chevronRight
                    color: Theme.inkSoft
                }
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusSmall - 1
        color: root.highlighted && root.enabled ? Theme.hover : "transparent"
    }
}
