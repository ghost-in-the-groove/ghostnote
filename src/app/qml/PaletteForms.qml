// SPDX-License-Identifier: AGPL-3.0-or-later
// The forms of a symbol side by side, each drawn, and how far it goes: under
// its card in the list, or in the box that opens beside it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Column {
    id: root

    required property SymbolPanel panel
    required property PanelSymbolState symbol
    /// Few forms fit side by side.
    property bool narrow: false
    /// Whether one of its drawings is under the hand.
    readonly property bool held: ((spreading.item as SpreadEditor)?.held ?? false)
                                 || ((curving.item as CurveEditor)?.held ?? false)

    // The curve drawn by hand is not chosen here: it is what the editor makes.
    // A strum and an arpeggio are chosen together, from the low notes up in the
    // first half of the row and from the high ones down in the other.
    readonly property var forms: {
        const own = of => of.forms.filter(form => form.id !== "custom").map(form => ({
                        symbol: of,
                        form: form
                    }));
        if (!symbol.spreads)
            return own(symbol);
        const both = ["strum", "arpeggio"].filter(id => panel.offers(id)).map(id => own(panel.symbol(id)));
        return [...both.map(forms => forms[0]), ...both.map(forms => forms[1])];
    }
    readonly property bool longNames: forms.some(at => /\S{12}/.test(at.form.name))
    readonly property int columns: symbol.spreads ? (narrow ? 2 : forms.length)
                                   : narrow || (forms.length === 4 && longNames) ? 2
                                   : forms.length === 4 || forms.length > 6 ? 4 : 3

    signal chosen(PanelSymbolState symbol, string form, int amount)
    signal rested(Item over, PanelSymbolState symbol, string form, int amount)
    signal passed(Item over)

    spacing: 6

    // Which half of the row goes which way.
    Row {
        id: orders

        width: parent.width
        visible: root.symbol.spreads && !root.narrow

        Repeater {
            model: [qsTranslate("EffectsPalette", "From low to high"),
                    qsTranslate("EffectsPalette", "From high to low")]

            PlainLabel {
                required property string modelData
                required property int index

                width: orders.width / 2
                text: modelData
                font.pixelSize: Theme.fontSmall
                horizontalAlignment: Text.AlignHCenter
                color: Theme.inkSoft

                Rectangle {
                    visible: parent.index === 1
                    width: 1
                    height: parent.height
                    color: Theme.line
                }
            }
        }
    }

    Grid {
        width: parent.width
        columns: root.columns
        spacing: 4
        Accessible.role: Accessible.Grouping
        Accessible.name: root.symbol.name

        Repeater {
            model: root.forms

            AbstractButton {
                id: option

                required property var modelData
                readonly property PanelSymbolState of: modelData.symbol
                readonly property var form: modelData.form
                readonly property bool active: of.form === form.id
                // Read again whenever what the note has changes.
                readonly property string refusal: root.panel.revision >= 0
                                                  ? root.panel.refusal(of.id, form.id) : ""
                readonly property color paper: active
                                               ? Qt.tint(Theme.surface, Qt.alpha(Theme.accentInk, 0.15))
                                               : Theme.surface

                objectName: "form-" + of.id + "-" + form.id
                width: (root.width - (root.columns - 1) * 4) / root.columns
                height: picture.height + Theme.scaled(31) + 4
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                opacity: refusal.length > 0 ? 0.45 : 1
                Accessible.role: Accessible.RadioButton
                Accessible.name: form.name
                Accessible.description: refusal.length > 0 ? refusal : form.does
                Accessible.checked: active
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                onClicked: root.chosen(of, form.id, 0)
                onHoveredChanged: hovered ? root.rested(option, of, form.id, 0) : root.passed(option)
                onVisualFocusChanged: visualFocus ? root.rested(option, of, form.id, 0) : root.passed(option)

                HoverHandler { cursorShape: Qt.PointingHandCursor }

                background: Rectangle {
                    radius: 7
                    color: option.active ? option.paper : option.hovered ? Theme.hover : "transparent"
                    border.width: option.visualFocus ? 2 : option.active ? 1 : 0
                    border.color: option.visualFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.55)
                }
                contentItem: Item {
                    PalettePicture {
                        id: picture

                        x: 2
                        y: 2
                        width: parent.width - 4
                        symbol: option.of
                        form: option.form.id
                        amount: option.of.amount
                        paper: option.paper
                        mark: option.active ? Theme.accentInk : Theme.ink
                    }
                    PlainLabel {
                        anchors.top: picture.bottom
                        width: parent.width
                        text: option.form.name
                        font.pixelSize: Theme.fontSmall
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        color: Theme.ink
                    }
                }
            }
        }
    }

    Rectangle {
        width: parent.width
        height: 1
        visible: amounts.visible
        color: Theme.line
    }

    Row {
        id: amounts

        width: parent.width
        spacing: 8
        visible: root.symbol.amounts.length > 0

        PlainLabel {
            id: howFar

            anchors.verticalCenter: parent.verticalCenter
            visible: !root.narrow
            text: qsTranslate("EffectsPalette", "How far, in steps")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        Row {
            id: choices

            readonly property real room: amounts.width - (howFar.visible ? howFar.width + 8 : 0)

            // An amount asked for of what goes nowhere is one of the first form.
            readonly property string form: root.symbol.goesFar(root.symbol.shown) ? root.symbol.shown
                                                                                  : root.symbol.forms[0].id

            spacing: 2
            Accessible.role: Accessible.Grouping
            Accessible.name: howFar.text

            Repeater {
                model: root.symbol.amounts

                AbstractButton {
                    id: amount

                    required property int modelData
                    readonly property bool active: root.symbol.form === choices.form
                                                   && root.symbol.amount === modelData

                    width: (choices.room - (root.symbol.amounts.length - 1) * 2) / root.symbol.amounts.length
                    height: Theme.scaled(30)
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: root.symbol.amountText(modelData)
                    Accessible.checked: active
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onClicked: root.chosen(root.symbol, choices.form, modelData)
                    onHoveredChanged: hovered ? root.rested(amount, root.symbol, choices.form, modelData) : root.passed(amount)

                    HoverHandler { cursorShape: Qt.PointingHandCursor }

                    background: PaletteLit {
                        lit: amount.active
                        hovered: amount.hovered
                        focused: amount.visualFocus
                    }
                    contentItem: PlainLabel {
                        text: root.symbol.amountText(amount.modelData)
                        font.pixelSize: Theme.fontTitle
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: amount.active ? Theme.accentInk : Theme.ink
                    }
                }
            }
        }
    }

    Rectangle {
        width: parent.width
        height: 1
        visible: root.symbol.spreads
        color: Theme.line
    }
    Loader {
        id: spreading

        width: parent.width
        active: root.symbol.spreads
        visible: active
        sourceComponent: SpreadEditor {
            panel: root.panel
            symbol: root.symbol
        }
    }
    Loader {
        id: curving

        width: parent.width
        active: root.symbol.curve
        visible: active
        sourceComponent: CurveEditor {
            panel: root.panel
            symbol: root.symbol
        }
    }
}
