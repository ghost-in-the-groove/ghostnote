// SPDX-License-Identifier: AGPL-3.0-or-later
// Every symbol at a glance: signs alone, a family on each row, as tall as the
// panel lets them. Bars part the kinds of a row, lines the groups.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property SymbolPanel panel
    /// The panel's `rows` for the player it is for.
    required property var rows
    property bool narrow: false

    /// The longest row, the bends with the whammy bar, has twelve signs.
    readonly property real cell: Math.max(24, Math.min(38, (width - 26) / 12)) * Theme.scaled(100) / 100
    readonly property int headings: rows.filter(row => row.opens).length
    /// How tall a row is: up to 42, no less than a finger needs.
    readonly property real tall: Math.max(Theme.scaled(25),
                                          Math.min(Theme.scaled(42),
                                                   (height - 5 - headings * 10) / Math.max(1, rows.length)))

    signal chosen(PanelSymbolState symbol, string form, int amount, Item over)
    signal unfold(PanelSymbolState symbol, Item over)
    /// `text` is what the cell does, with its key (KeyMap.tip()) when it is not a
    /// symbol's.
    signal rested(Item over, PanelSymbolState symbol, string form, int amount, string text)
    signal passed(Item over)

    component Cell: AbstractButton {
        id: cell

        required property var modelData
        readonly property string kind: modelData.kind
        readonly property PanelSymbolState symbol: modelData.symbol ?? null
        readonly property string form: modelData.form ?? (symbol ? symbol.shown : "")
        readonly property int amount: modelData.amount ?? 0
        readonly property int step: modelData.step ?? 0
        readonly property bool active: symbol !== null && symbol.form.length > 0
                                       && (kind === "more" || (kind === "amount" ? symbol.amount === amount
                                                                                 : symbol.form === form))
        readonly property bool refused: kind === "semitone"
                                        ? !(step > 0 ? root.panel.canRaise : root.panel.canLower)
                                        : kind === "form" && !active && root.visible && root.panel.revision >= 0
                                          && root.panel.refusal(symbol.id, form).length > 0
        readonly property string says: kind === "semitone"
                                       ? (step > 0 ? qsTranslate("EffectsPalette", "Up a semitone")
                                                   : qsTranslate("EffectsPalette", "Down a semitone"))
                                       : kind === "more" ? symbol.name
                                       : kind === "amount" ? symbol.name + " " + symbol.amountText(amount)
                                       : symbol.formName(form)
        readonly property string tip: says
        readonly property bool opens: kind === "more" || (kind === "form" && symbol.adjustable)

        objectName: kind === "semitone" ? (step > 0 ? "allUp" : "allDown")
                                        : "all-" + symbol.id + (kind === "form" ? "-" + form
                                                                : kind === "amount" ? "-" + amount : "")
        width: root.cell
        height: root.tall
        // A tall row keeps its boxes about square, round the sign.
        topInset: Math.max(0, (height - width - 4) / 2)
        bottomInset: topInset
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        opacity: refused ? 0.38 : 1
        Accessible.role: symbol === null || symbol.action || kind === "more" ? Accessible.Button
                                                                             : Accessible.CheckBox
        Accessible.name: says
        Accessible.checked: active
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        onClicked: {
            if (kind === "semitone")
                root.panel.shift(step);
            else if (kind === "more")
                root.unfold(symbol, cell);
            else
                root.chosen(symbol, form, amount, cell);
        }
        function tell() {
            root.rested(cell, kind === "more" ? null : symbol, form, amount,
                        KeyMap.tip(says, kind === "semitone" ? KeyNames.native(step > 0 ? "Alt+Up" : "Alt+Down") : ""));
        }
        onHoveredChanged: hovered ? tell() : root.passed(cell)
        onVisualFocusChanged: visualFocus ? tell() : root.passed(cell)

        HoverHandler { cursorShape: Qt.PointingHandCursor }
        TapHandler {
            acceptedButtons: Qt.RightButton
            enabled: cell.symbol !== null && cell.symbol.forms.length > 1
            onTapped: root.unfold(cell.symbol, cell)
        }

        background: PaletteLit {
            lit: cell.active
            hovered: cell.hovered
            focused: cell.visualFocus
        }
        contentItem: Item {
            PaletteSign {
                anchors.centerIn: parent
                visible: cell.kind !== "amount"
                sign: cell.kind === "semitone" ? (cell.step > 0 ? "g:e262" : "g:e260")
                      : cell.kind === "form" ? cell.modelData.sign
                      : cell.symbol ? cell.symbol.formSign(cell.symbol.shown) : ""
                limit: Theme.scaled(21)
                letters: root.narrow ? Theme.scaled(10) : Theme.scaled(11)
                color: cell.active ? Theme.accentInk : Theme.ink
            }
            PlainLabel {
                anchors.centerIn: parent
                visible: cell.kind === "amount"
                text: visible ? cell.symbol.amountText(cell.amount) : ""
                font.pixelSize: root.narrow ? Theme.fontCaption : Theme.fontSmall
                color: cell.active ? Theme.accentInk : Theme.inkSoft
            }
            // The corner that says a right click opens something.
            Icon {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 1
                anchors.bottomMargin: cell.bottomInset + 1
                width: 6
                height: 6
                visible: cell.opens
                path: "M22 2V22H2Z"
                solid: true
                color: Theme.faint
            }
        }
    }

    Flickable {
        id: flick

        anchors.fill: parent
        contentHeight: lines.height + 10
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: Scroll {}

        Column {
            id: lines

            y: 5
            width: flick.width

            Repeater {
                model: root.rows

                Item {
                    id: line

                    required property var modelData
                    required property int index

                    width: lines.width
                    height: blocks.height + (modelData.opens ? 10 : 0)

                    Rectangle {
                        y: 5
                        width: parent.width
                        height: 1
                        visible: line.modelData.opens
                        color: Theme.line
                    }
                    Flow {
                        id: blocks

                        y: line.modelData.opens ? 10 : 0
                        width: parent.width

                        Repeater {
                            model: line.modelData.blocks

                            Item {
                                id: block

                                required property var modelData
                                required property int index
                                readonly property bool apart: modelData.apart
                                readonly property bool first: index === 0
                                // The air a bar needs to part two kinds.
                                readonly property real air: first ? 0 : apart && !root.narrow ? 12 : 5

                                width: air + cells.width
                                height: root.tall

                                Rectangle {
                                    x: block.apart ? Math.floor(block.air / 2) - 1 : 2
                                    y: block.apart ? -5 : (parent.height - height) / 2
                                    width: 1
                                    height: block.apart ? parent.height + 5 : 14
                                    visible: !block.first
                                    color: block.apart ? Theme.line : Theme.faint
                                }
                                Row {
                                    id: cells

                                    x: block.air

                                    Repeater {
                                        model: block.modelData.cells

                                        Cell {}
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
