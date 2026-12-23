// SPDX-License-Identifier: AGPL-3.0-or-later
// A button with words on it. `kind` says what it is among its neighbours:
// "main" is the one a dialog or a pane is there for (filled with the accent),
// "danger" takes something away, and a plain one does anything else.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    property string kind: "plain"
    /// A line icon before the words.
    property string iconPath

    /// The words are cut for want of room.
    readonly property alias cut: label.truncated
    /// Off where the button's own tip says cut words whole.
    property alias tells: label.tells

    readonly property bool main: kind === "main"
    readonly property color ink: main ? Theme.accentText : kind === "danger" ? Theme.dangerInk : Theme.ink

    implicitHeight: Theme.control
    implicitWidth: Math.ceil(label.implicitWidth + row.iconRoom) + 28
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    opacity: enabled ? 1.0 : 0.38
    Accessible.role: Accessible.Button
    Accessible.name: text

    // A click leaves the keyboard where it is, but for a number being typed:
    // taking it from the field keeps the number, so that the button (a
    // dialog's OK) acts on what is shown.
    onPressed: {
        if (Window.activeFocusItem?.holdsNumber === true)
            root.forceActiveFocus(Qt.MouseFocusReason);
    }

    contentItem: Item {
        Row {
            id: row

            readonly property real iconRoom: root.iconPath.length > 0 ? 16 + spacing : 0

            anchors.centerIn: parent
            spacing: 7

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.iconPath.length > 0
                width: 16
                height: 16
                path: root.iconPath
                color: root.ink
            }
            PlainLabel {
                id: label

                anchors.verticalCenter: parent.verticalCenter
                // A button held narrower than its words cuts them.
                width: Math.min(implicitWidth, Math.max(0, root.width - 8 - row.iconRoom))
                elide: Text.ElideRight
                text: root.text
                font.pixelSize: Theme.fontBody
                font.weight: root.main ? Font.DemiBold : Font.Normal
                color: root.ink
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.main ? (root.down ? Qt.darker(Theme.accent, 1.18)
                                      : root.hovered ? Qt.lighter(Theme.accent, 1.12) : Theme.accent)
                         : root.down ? Theme.pressed : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : root.main ? 0 : 1
        border.color: root.visualFocus ? (root.main ? Theme.ink : Theme.accentInk) : Theme.line
    }
}
