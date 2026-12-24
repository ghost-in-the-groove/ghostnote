// SPDX-License-Identifier: AGPL-3.0-or-later
// The name of a part of the piano roll in its left column (ADR-0487): an arrow,
// its icon and its name. A click folds the part to a line, or opens it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    property string glyph
    property bool folded: false
    /// The column is folded itself: only the arrow and the icon fit.
    property bool thin: false
    /// The height its name is centred in, at the top of a taller cell.
    readonly property real band: Math.min(height, Theme.scaled(24))
    /// The arrow points sideways, for the column that folds to its side.
    property bool sideways: false

    /// The right button asks for its menu.
    signal menuRequested

    HoverHandler {
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested()
    }

    implicitHeight: Theme.scaled(24)
    padding: 0
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.role: Accessible.Button
    Accessible.name: folded ? qsTr("Open %1").arg(text) : qsTr("Fold %1").arg(text)

    background: Rectangle {
        color: root.pressed ? Theme.pressed : root.hovered && root.enabled ? Theme.accentWash : Theme.bar
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accentInk
    }

    contentItem: Item {
        readonly property color ink: root.hovered ? Theme.accentInk : Theme.ink

        Icon {
            x: 2
            y: (root.band - height) / 2
            width: Theme.scaled(16)
            height: width
            path: root.sideways ? (root.folded ? Icons.unfoldSide : Icons.foldSide)
                                : (root.folded ? Icons.chevronRight : Icons.chevronDown)
            color: root.hovered ? Theme.accentInk : Theme.inkSoft
        }
        Icon {
            x: Theme.scaled(20)
            y: (root.band - height) / 2
            width: Theme.scaled(16)
            height: width
            path: root.glyph
            color: parent.ink
        }
        PlainLabel {
            x: Theme.scaled(41)
            width: parent.width - x - 2
            y: (root.band - height) / 2
            visible: !root.thin
            text: root.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            color: parent.ink
        }
    }

    ToolTip.visible: hovered && thin
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: Accessible.name
}
