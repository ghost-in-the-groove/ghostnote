// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    property string path
    property bool solid: false
    /// The icon after the word: the arrow of what opens a list.
    property bool trailing: false
    property string hint: text
    property color tint: Theme.accentInk
    property bool struck: false
    property bool small: false
    property int textSize: small ? Theme.fontCaption : Theme.fontSmall
    property int iconSize: small ? 15 : 18
    /// The word and the icon, off and checked, and what lies under them checked.
    property color ink: Theme.ink
    property color inkOn: Qt.tint(tint, Qt.alpha(Theme.ink, 0.48))
    property color iconInk: Theme.inkSoft
    property color wash: Qt.alpha(tint, 0.18)
    property int rounding: Theme.radiusSmall
    /// Set by a press, which may open a menu where the tip would be: the tip
    /// stays away until the pointer has left.
    property bool quiet: false
    signal triggered(bool linked)

    implicitHeight: small ? 21 : Theme.toolSmall
    implicitWidth: Math.max(implicitHeight, contentItem.implicitWidth + (small ? 6 : 12))
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    opacity: enabled ? 1 : 0.4
    Accessible.name: hint
    ToolTip.visible: hovered && !quiet && hint.length > 0
    ToolTip.text: hint
    ToolTip.delay: Theme.tipDelay
    property bool linking: false
    onClicked: triggered(linking)
    onHoveredChanged: {
        if (!hovered)
            quiet = false;
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onPressed: mouse => {
            root.quiet = true;
            root.linking = (mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
            mouse.accepted = false;
        }
    }
    Keys.onPressed: event => linking = (event.modifiers & Qt.ControlModifier) !== 0
    background: Rectangle {
        radius: root.rounding
        color: root.checked ? Qt.tint(root.wash, root.hovered ? Theme.hover : "transparent")
             : root.pressed ? Theme.pressed : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accentInk
    }
    contentItem: Item {
        implicitWidth: label.implicitWidth + (root.path ? root.iconSize + (root.text ? 4 : 0) : 0)
        Row {
            anchors.centerIn: parent
            spacing: 4
            layoutDirection: root.trailing ? Qt.RightToLeft : Qt.LeftToRight
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.path.length > 0
                width: root.iconSize
                height: width
                path: root.path
                // As small as this, the usual line reads grey.
                lineWidth: root.iconSize < 16 ? 2.2 : 1.8
                solid: root.solid
                color: root.checked ? root.tint : root.iconInk
            }
            PlainLabel {
                id: label
                tells: root.hint.length === 0
                visible: root.text.length > 0
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, Math.max(0, root.width - (root.path ? root.iconSize + 6 : 4)))
                text: root.text
                font.pixelSize: root.textSize
                height: root.height
                padding: 0
                verticalAlignment: Text.AlignVCenter
                font.strikeout: root.struck
                font.weight: root.checked ? Font.DemiBold : Font.Normal
                color: root.checked ? root.inkOn : root.ink
                elide: Text.ElideRight
            }
        }
    }
}
