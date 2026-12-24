// SPDX-License-Identifier: AGPL-3.0-or-later
// A symbol of the side panel: its picture, its name and its key, on a card or
// on a row of the list. Lit while the note has it, dimmed when it cannot.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property PanelSymbolState symbol
    /// The key that puts it on, "" for none.
    property string key
    /// On a row, the picture beside the name; on a card, over it.
    property bool row: false
    /// Whether its other forms are shown under it.
    property bool unfolded: false
    /// The width of the card its picture is painted for.
    property real drawnWidth: width

    readonly property bool active: symbol.form.length > 0
    readonly property bool refused: symbol.refusal.length > 0
    readonly property string tip: active && symbol.usual && key.length > 0
                                  ? qsTranslate("EffectsPalette", "%1 (%2)").arg(symbol.label).arg(key)
                                  : symbol.label
    readonly property bool hasForms: symbol.forms.length > 1
    readonly property color paper: active
                                   ? Qt.tint(Theme.surface, Qt.alpha(Theme.accentInk, 0.15))
                                   : Theme.surface

    signal chosen
    signal unfold
    signal menuRequested
    signal rested(Item over)
    signal passed(Item over)

    implicitHeight: row ? Math.max(Theme.scaled(44), name.implicitHeight + 8)
                        : Math.max(Theme.scaled(88),
                                   picture.implicitHeight + Theme.scaled(31) + 8)

    /// Draws the eye to it for a moment.
    function flash() {
        flasher.restart();
    }

    Rectangle {
        anchors.fill: parent
        radius: 7
        color: root.paper
        border.width: 1
        border.color: root.active ? Qt.alpha(Theme.accentInk, 0.55)
                      : go.hovered || more.hovered || root.unfolded ? Theme.faint : "transparent"
    }

    AbstractButton {
        id: go

        objectName: "symbol-" + root.symbol.id
        anchors.fill: parent
        // Tab reaches it (ADR-0235); a click leaves the keyboard with the score.
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        opacity: root.refused ? 0.45 : 1
        Accessible.role: root.symbol.action ? Accessible.Button : Accessible.CheckBox
        Accessible.name: root.symbol.title
        Accessible.description: root.refused ? root.symbol.refusal
                                             : root.symbol.formDoes(root.symbol.shown)
        Accessible.checked: root.active
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        onClicked: root.chosen()
        onHoveredChanged: hovered ? root.rested(root) : root.passed(root)
        onVisualFocusChanged: visualFocus ? root.rested(root) : root.passed(root)

        HoverHandler { cursorShape: Qt.PointingHandCursor }
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: root.menuRequested()
        }

        PalettePicture {
            id: picture

            x: 4
            y: root.row ? (parent.height - height) / 2 : 3
            width: root.row ? Theme.scaled(70) : parent.width - 8
            height: root.row ? Theme.scaled(40) : implicitHeight
            drawn: root.row ? Qt.size(width, height)
                            : Qt.size(root.drawnWidth - 8, heightFor(root.drawnWidth - 8))
            symbol: root.symbol
            form: root.symbol.shown
            amount: root.symbol.amount
            paper: root.paper
            mark: root.active ? Theme.accentInk : Theme.ink
        }
        PlainLabel {
            id: name

            x: root.row ? picture.x + picture.width + 8 : 7
            y: root.row ? (parent.height - height) / 2 : picture.y + picture.height + 1
            width: parent.width - x - (root.row ? Theme.scaled(34) + keyCap.width
                                                : root.hasForms ? Theme.scaled(24) : 4)
            text: root.symbol.title
            font.pixelSize: root.row ? Theme.scaled(14) : Theme.fontSmall
            lineHeight: 1.05
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            color: root.active ? Theme.accentInk : Theme.ink
        }
        PaletteKey {
            id: keyCap

            anchors.right: parent.right
            anchors.rightMargin: root.hasForms ? (root.row ? Theme.scaled(36) : Theme.scaled(24)) : 4
            anchors.bottom: root.row ? undefined : parent.bottom
            anchors.bottomMargin: 5
            anchors.verticalCenter: root.row ? parent.verticalCenter : undefined
            // One of several keys is said where the pointer rests.
            text: root.key.length === 1 ? root.key : ""
        }

        Rectangle {
            anchors.fill: parent
            radius: 7
            visible: go.visualFocus
            color: "transparent"
            border.width: 2
            border.color: Theme.accentInk
        }
    }

    AbstractButton {
        id: more

        objectName: "forms-" + root.symbol.id
        visible: root.hasForms
        width: root.row ? Theme.scaled(28) : Theme.scaled(22)
        height: width
        anchors.right: parent.right
        anchors.bottom: root.row ? undefined : parent.bottom
        anchors.verticalCenter: root.row ? parent.verticalCenter : undefined
        anchors.margins: root.row ? 4 : 2
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.name: qsTranslate("EffectsPalette", "%n form(s) of %1", "", root.symbol.forms.length)
                             .arg(root.symbol.name)
        Accessible.description: root.unfolded ? qsTranslate("EffectsPalette", "Shown") : ""
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        onClicked: root.unfold()

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: Rectangle {
            radius: Theme.radiusSmall
            color: more.hovered ? Theme.hover : "transparent"
            border.width: more.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(14)
                height: width
                path: root.unfolded ? Icons.chevronUp : Icons.chevronDown
                color: more.hovered ? Theme.ink : Theme.inkSoft
            }
        }
    }

    Rectangle {
        id: ring

        anchors.fill: parent
        anchors.margins: -2
        radius: 9
        color: "transparent"
        border.width: 3
        border.color: Theme.accentInk
        opacity: 0

        SequentialAnimation {
            id: flasher

            PropertyAction { target: ring; property: "opacity"; value: 1 }
            PauseAnimation { duration: 600 }
            NumberAnimation { target: ring; property: "opacity"; to: 0; duration: Theme.motion(400) }
        }
    }
}
