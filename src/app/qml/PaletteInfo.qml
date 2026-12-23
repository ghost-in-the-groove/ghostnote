// SPDX-License-Identifier: AGPL-3.0-or-later
// What the symbol under the pointer is: its picture on the page's paper, its
// name, what it does, and why it cannot go there or what it would replace.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    required property SymbolPanel panel
    /// Null shows how to use it.
    property PanelSymbolState symbol: null
    property string form
    property int amount: 0
    property string key
    property bool narrow: false

    readonly property bool active: symbol !== null && symbol.form === form
    // Read again whenever the caret's note changes.
    readonly property string refusal: panel.revision >= 0 && symbol ? panel.refusal(symbol.id, form) : ""
    readonly property string replaced: panel.revision >= 0 && symbol && refusal.length === 0
                                       ? panel.replaced(symbol.id, form) : ""
    readonly property int far: !symbol || !symbol.goesFar(form) ? 0
                               : amount > 0 ? amount : symbol.amount
    readonly property bool audible: symbol !== null && panel.sound !== null
                                    && panel.canHear(symbol.id)
    /// Beside the picture, or over it in a narrow panel.
    readonly property real playRoom: audible && !narrow ? Theme.scaled(28) : 0
    readonly property bool pinned: symbol !== null && panel.pinned.indexOf(symbol.id) >= 0

    implicitHeight: Math.max(Theme.scaled(84), (symbol ? Math.max(picture.height, words.height)
                                                       : hint.implicitHeight) + 17)
    color: Theme.surface

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    PlainLabel {
        id: hint

        anchors.verticalCenter: parent.verticalCenter
        x: 10
        width: parent.width - 20
        visible: !root.symbol
        text: qsTranslate("EffectsPalette",
                          "Rest the pointer on a symbol: here it says what it does.")
        font.pixelSize: Theme.fontBody
        wrapMode: Text.Wrap
        color: Theme.inkSoft
    }

    Loader {
        id: picture

        x: 10
        y: 9
        width: root.narrow ? Theme.scaled(78) : Theme.scaled(134)
        height: Math.round((width - root.playRoom) * 6.4 / 11)
        active: root.symbol !== null

        // The picture is a button that plays the symbol, with the sign of it.
        sourceComponent: AbstractButton {
            id: listen

            objectName: "hearSymbol"
            enabled: root.audible
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTranslate("EffectsPalette", "Listen")
            Accessible.ignored: !root.audible
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: qsTranslate("EffectsPalette", "Listen")
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: root.panel.hear(root.symbol.id, root.form, root.far)

            HoverHandler { cursorShape: Qt.PointingHandCursor }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: Theme.page
                border.width: listen.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }

            PalettePicture {
                width: parent.width - root.playRoom
                height: parent.height
                clip: true
                symbol: root.symbol
                form: root.form
                amount: root.far
                paper: Theme.page
                staff: Theme.pageStaff
                notes: Theme.pageInk
                mark: Theme.pageAccentInk
            }
            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(24)
                height: width
                radius: width / 2
                visible: root.audible
                color: Theme.accent

                Icon {
                    anchors.centerIn: parent
                    width: Theme.scaled(14)
                    height: width
                    path: Icons.play
                    filled: true
                    color: Theme.accentText
                }
            }
        }
    }

    Column {
        id: words

        x: picture.x + picture.width + 10
        y: 8
        width: parent.width - x - 10
        visible: root.symbol !== null
        spacing: 1

        // The key and the star go under the name when a long key leaves it no room.
        Flow {
            width: parent.width
            spacing: 5

            PlainLabel {
                id: title

                width: Math.min(implicitWidth, parent.width - star.width - 5
                                - (root.key.length === 1 ? cap.width + 5 : 0))
                text: root.symbol ? root.symbol.formName(root.form)
                                    + (root.far > 0 ? " " + root.symbol.amountText(root.far) : "") : ""
                font.pixelSize: Theme.scaled(14)
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                color: Theme.ink
            }
            Row {
                spacing: 5

                PaletteKey {
                    id: cap

                    anchors.verticalCenter: star.verticalCenter
                    text: root.key
                }
                AbstractButton {
                    id: star

                    objectName: "pinSymbol"
                    width: Theme.scaled(26)
                    height: Theme.scaled(22)
                    visible: root.symbol !== null && root.symbol.id !== "dynamic"
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    Accessible.role: Accessible.CheckBox
                    Accessible.name: tip
                    Accessible.checked: root.pinned
                    readonly property string tip: root.pinned ? qsTranslate("EffectsPalette", "Unpin")
                                                              : qsTranslate("EffectsPalette", "Pin to the top")
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onClicked: root.panel.togglePinned(root.symbol.id)

                    HoverHandler { cursorShape: Qt.PointingHandCursor }

                    background: PaletteLit {
                        hovered: star.hovered
                        focused: star.visualFocus
                    }
                    contentItem: Item {
                        Icon {
                            anchors.centerIn: parent
                            width: Theme.scaled(16)
                            height: width
                            path: Icons.star
                            filled: root.pinned
                            color: root.pinned ? Theme.accentInk : Theme.inkSoft
                        }
                    }
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: tip
                }
            }
        }
        PlainLabel {
            width: parent.width
            text: root.symbol ? root.symbol.formDoes(root.form) : ""
            font.pixelSize: Theme.fontBody
            wrapMode: Text.Wrap
            color: Theme.inkSoft
        }
        PlainLabel {
            objectName: "symbolWarning"
            width: parent.width
            visible: text.length > 0
            text: root.refusal.length > 0 ? root.refusal
                  : root.replaced.length > 0
                    ? qsTranslate("EffectsPalette", "Takes the place of “%1”.").arg(root.replaced) : ""
            font.pixelSize: Theme.fontBody
            wrapMode: Text.Wrap
            color: Theme.warning
        }
    }
}
