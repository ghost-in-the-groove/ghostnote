// SPDX-License-Identifier: AGPL-3.0-or-later
// The forms of a symbol in a box beside where it was asked for: from the whole
// view, the strip, a chip or a narrow panel, where they do not fit in place.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root

    required property SymbolPanel panel
    property PanelSymbolState symbol: null
    property rect beside

    /// The symbol the note has of those shown: a strum and an arpeggio are
    /// chosen in the same box.
    readonly property PanelSymbolState held: {
        if (!symbol?.spreads)
            return symbol;
        const strum = panel.symbol("strum");
        return strum.form.length > 0 ? strum : panel.symbol("arpeggio");
    }
    readonly property bool active: held !== null && held.form.length > 0

    signal chosen(PanelSymbolState symbol, string form, int amount)
    signal rested(Item over, PanelSymbolState symbol, string form, int amount)
    signal passed(Item over)

    /// Shows the forms of `wanted` by `item`.
    function show(wanted: PanelSymbolState, item: Item) {
        symbol = wanted;
        beside = item.mapToItem(parent, 0, 0, item.width, item.height);
        open();
    }
    /// The same, or closes them when they are there: the press that asks for it
    /// has just closed them.
    function toggle(wanted: PanelSymbolState, item: Item) {
        if (visible && symbol === wanted)
            close();
        else if (symbol !== wanted || Date.now() - closedAt > 400)
            show(wanted, item);
    }

    property double closedAt: 0
    onClosed: closedAt = Date.now()

    // Under what it belongs to, over it when there is no room, else beside it.
    readonly property bool below: beside.y + beside.height + 7 + height <= (parent?.height ?? 0) - 6
    readonly property bool above: beside.y - height - 7 >= 6
    readonly property real wantedX: below || above ? beside.x + beside.width / 2 - width / 2
                                                   : beside.x + beside.width + 10

    x: Math.max(6, Math.min((parent?.width ?? 0) - width - 6, wantedX))
    y: below ? beside.y + beside.height + 7 : above ? beside.y - height - 7
       : Math.max(6, Math.min((parent?.height ?? 0) - height - 6, beside.y + (beside.height - height) / 2))
    width: Math.min(Theme.scaled(330), (parent?.width ?? 400) - 12)
    padding: 6
    topPadding: 4
    popupType: Popup.Item
    focus: true
    // While a drawing is dragged, Escape is the drag's, not the popup's to close.
    closePolicy: (forms.item as PaletteForms)?.held ? Popup.CloseOnPressOutside
                                                    : Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        radius: Theme.radiusSheet
        color: Theme.bar
        border.width: 1
        border.color: Theme.faint

        Elevation { radius: parent.radius }
    }

    component HeadButton: AbstractButton {
        id: head

        height: Theme.scaled(28)
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: PaletteLit {
            hovered: head.hovered
            focused: head.visualFocus
        }
    }

    contentItem: Column {
        spacing: 4

        Item {
            width: parent.width
            height: Theme.scaled(28)

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: 6
                anchors.right: remove.visible ? remove.left : closeButton.left
                text: !root.symbol ? ""
                      : root.symbol.spreads && root.panel.offers("strum")
                        ? qsTranslate("EffectsPalette", "Strum and arpeggio") : root.symbol.name
                font.pixelSize: Theme.scaled(14)
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                color: Theme.ink
            }
            HeadButton {
                id: remove

                objectName: "removeSymbol"
                anchors.right: closeButton.left
                width: implicitContentWidth + 14
                visible: root.active
                Accessible.name: text
                text: qsTranslate("EffectsPalette", "Remove")
                onClicked: {
                    root.panel.remove(root.held.id);
                    root.close();
                }
                contentItem: PlainLabel {
                    text: remove.text
                    font.pixelSize: Theme.fontBody
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: remove.hovered ? Theme.ink : Theme.inkSoft
                }
            }
            HeadButton {
                id: closeButton

                anchors.right: parent.right
                width: Theme.scaled(28)
                Accessible.name: qsTranslate("EffectsPalette", "Close")
                onClicked: root.close()
                contentItem: Item {
                    Icon {
                        anchors.centerIn: parent
                        width: Theme.scaled(16)
                        height: width
                        path: Icons.close
                        color: closeButton.hovered ? Theme.ink : Theme.inkSoft
                    }
                }
            }
        }

        Rectangle {
            width: parent.width
            height: forms.height + 8
            radius: 8
            color: Theme.surface

            Loader {
                id: forms

                x: 4
                y: 4
                width: parent.width - 8
                active: root.symbol !== null
                sourceComponent: PaletteForms {
                    panel: root.panel
                    symbol: root.symbol
                    onChosen: (symbol, form, amount) => root.chosen(symbol, form, amount)
                    onRested: (over, symbol, form, amount) => root.rested(over, symbol, form, amount)
                    onPassed: over => root.passed(over)
                }
            }
        }
    }
}
