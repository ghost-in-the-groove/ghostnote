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

    // The curve drawn by hand is not chosen here: it is what the editor makes.
    readonly property var forms: symbol.forms.filter(form => form.id !== "custom")
    readonly property bool longNames: forms.some(form => /\S{12}/.test(form.name))
    readonly property int columns: narrow || (forms.length === 4 && longNames) ? 2
                                   : forms.length === 4 || forms.length > 6 ? 4 : 3

    signal chosen(string form, int amount)
    signal rested(Item over, string form, int amount)
    signal passed

    spacing: 6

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
                readonly property bool active: root.symbol.form === modelData.id
                // Read again whenever what the note has changes.
                readonly property string refusal: {
                    root.symbol.form;
                    root.panel.present;
                    return root.panel.refusal(root.symbol.id, modelData.id);
                }
                readonly property color paper: active
                                               ? Qt.tint(Theme.surface, Qt.alpha(Theme.accentInk, 0.15))
                                               : Theme.surface

                objectName: "form-" + root.symbol.id + "-" + modelData.id
                width: (root.width - (root.columns - 1) * 4) / root.columns
                height: picture.height + Theme.scaled(31) + 4
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                opacity: refusal.length > 0 ? 0.45 : 1
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.name
                Accessible.description: refusal.length > 0 ? refusal : modelData.does
                Accessible.checked: active
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                onClicked: root.chosen(modelData.id, 0)
                onHoveredChanged: hovered ? root.rested(option, modelData.id, 0) : root.passed()
                onVisualFocusChanged: visualFocus ? root.rested(option, modelData.id, 0) : root.passed()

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
                        symbol: root.symbol
                        form: option.modelData.id
                        amount: root.symbol.amount
                        paper: option.paper
                        mark: option.active ? Theme.accentInk : Theme.ink
                    }
                    PlainLabel {
                        anchors.top: picture.bottom
                        width: parent.width
                        text: option.modelData.name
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

            spacing: 2
            Accessible.role: Accessible.Grouping
            Accessible.name: howFar.text

            Repeater {
                model: root.symbol.amounts

                AbstractButton {
                    id: amount

                    required property int modelData
                    readonly property bool active: root.symbol.form.length > 0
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
                    onClicked: root.chosen(root.symbol.shown, modelData)
                    onHoveredChanged: hovered ? root.rested(amount, root.symbol.shown, modelData) : root.passed()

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

    Loader {
        width: parent.width
        active: root.symbol.curve
        visible: active
        sourceComponent: CurveEditor {
            panel: root.panel
            symbol: root.symbol
        }
    }
}
