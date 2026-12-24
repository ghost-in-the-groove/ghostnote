// SPDX-License-Identifier: AGPL-3.0-or-later
// A tool in the lower panel's header (ADR-0488): an icon and its word, which
// goes when the header is tight. `bare` is its width without the word and
// `wordRoom` what the word adds: numbers worked out from its parts, so that
// the header picks how tight it is without laying anything out.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    property string path
    property string tip
    property string keys
    /// It opens a menu: a chevron after the word.
    property bool opens: false
    /// It is there; hidden by this, the header does not count it.
    property bool shown: true
    /// It has options in a button beside it, and loses its word first.
    property bool splits: false
    /// The wheel or a menu does it too: the first to go where room is least.
    property bool spare: false
    property int tight: (parent as HeadTools)?.tight ?? 0
    readonly property bool worded: tight === 0 || (tight === 1 && !splits)
    /// The word stays whatever the room, as a name does.
    property bool keepsWord: false
    /// The word can be this wide at most.
    property real widest: 1000
    /// Its colour while it is on.
    property color tint: Theme.accentInk
    /// Something waits under it: a dot on its corner.
    property bool marked: false

    readonly property real textRoom: text.length > 0 ? Math.min(widest, Math.ceil(ruler.advanceWidth)) + 5 : 0
    readonly property real bare: Theme.scaled(path.length > 0 ? 28 : 5) + (opens ? Theme.scaled(12) : 0)
                                 + (keepsWord ? textRoom + 6 : 0)
    readonly property real wordRoom: keepsWord ? 0 : textRoom > 0 ? textRoom + 6 : 0
    readonly property bool spoken: textRoom > 0 && (keepsWord || worded)

    visible: shown && !(spare && tight >= 3)
    implicitHeight: Theme.toolSmall
    implicitWidth: bare + (worded ? wordRoom : 0)
    padding: 0
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    opacity: enabled ? 1 : 0.4
    Accessible.name: text.length > 0 ? text : tip
    ToolTip.visible: hovered && !pressed && !(opens && checked) && ToolTip.text.length > 0
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: KeyMap.tip(tip.length > 0 ? tip : text, keys)

    HoverHandler {
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    TextMetrics {
        id: ruler

        font.family: label.font.family
        font.pixelSize: Theme.fontSmall
        font.weight: label.font.weight
        text: root.text
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.checked ? Qt.alpha(root.tint, root.hovered ? 0.3 : Theme.dark ? 0.22 : 0.13)
             : root.pressed ? Theme.pressed : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accentInk
    }
    contentItem: Item {
        Icon {
            id: drawing

            visible: root.path.length > 0
            x: root.spoken || root.opens ? Theme.scaled(6) : (parent.width - width) / 2
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(18)
            height: width
            path: root.path
            color: root.checked ? root.tint : Theme.ink
        }
        PlainLabel {
            id: label

            visible: root.spoken
            x: root.path.length > 0 ? drawing.x + drawing.width + 5 : Theme.scaled(8)
            width: root.textRoom - 5
            anchors.verticalCenter: parent.verticalCenter
            tells: false
            text: root.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            font.weight: root.keepsWord ? Font.DemiBold : Font.Normal
            color: root.checked ? root.tint : Theme.ink
        }
        Icon {
            visible: root.opens
            anchors.right: parent.right
            anchors.rightMargin: Theme.scaled(4)
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(12)
            height: width
            lineWidth: 2.4
            path: Icons.chevronDown
            color: Theme.inkSoft
        }
        Rectangle {
            visible: root.marked
            x: root.path.length > 0 ? drawing.x + drawing.width - 4 : root.width - 9
            y: 4
            width: 7
            height: 7
            radius: 3.5
            color: Theme.accent
            border.width: 1
            border.color: Theme.bar
        }
    }
}
