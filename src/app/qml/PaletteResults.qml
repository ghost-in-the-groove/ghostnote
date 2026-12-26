// SPDX-License-Identifier: AGPL-3.0-or-later
// What was looked for in the side panel, the best first, and whose are the
// symbols this instrument does not have.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Column {
    id: root

    required property SymbolPanel panel
    required property string text
    property var keyOf: (symbol, form, amount) => ""
    /// The row Enter puts on.
    property int cursor: 0

    // Both answer for the panel's player, and are asked again with another one.
    readonly property var hits: panel.player.length > 0 ? panel.find(text) : []
    readonly property var others: panel.player.length > 0 ? panel.foreign(text) : []

    signal chosen(PanelSymbolState symbol, string form, int amount)
    signal rested(Item over, PanelSymbolState symbol, string form, int amount)
    signal passed(Item over)
    signal reached(Item row)

    // The best one is shown at once, as if the pointer rested on it.
    onHitsChanged: {
        cursor = 0;
        if (hits.length > 0)
            rested(root, hits[0].symbol, hits[0].form, hits[0].amount);
        else
            passed(null);
    }

    function step(by: int) {
        if (hits.length === 0)
            return;
        cursor = Math.max(0, Math.min(hits.length - 1, cursor + by));
        const row = rows.itemAt(cursor);
        if (row) {
            reached(row);
            rested(row, hits[cursor].symbol, hits[cursor].form, hits[cursor].amount);
        }
    }
    function accept() {
        const hit = hits[cursor];
        if (hit)
            chosen(hit.symbol, hit.form, hit.amount);
    }

    // The word looked for, in the accent within the name.
    function marked(name: string): string {
        const plain = text => text.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase();
        const escape = text => text.replace(/&/g, "&amp;").replace(/</g, "&lt;");
        const word = plain(text).trim().split(/\s+/)[0] ?? "";
        const at = word.length > 0 ? plain(name).indexOf(word) : -1;
        return at < 0 ? escape(name)
                      : escape(name.slice(0, at)) + "<b><font color=\"" + Theme.accentInk + "\">"
                        + escape(name.slice(at, at + word.length)) + "</font></b>"
                        + escape(name.slice(at + word.length));
    }

    spacing: 3
    Accessible.role: Accessible.List
    Accessible.name: qsTranslate("EffectsPalette", "Symbols found")

    Repeater {
        id: rows

        // Another letter keeps the rows still found, with their drawing made.
        model: FoundRows {
            rows: root.hits
            key: "key"
        }

        AbstractButton {
            id: row

            required property var modelData
            required property int index
            readonly property PanelSymbolState symbol: modelData.symbol
            readonly property bool active: symbol.form === modelData.form
                                           && (modelData.amount === 0 || symbol.amount === modelData.amount)
            readonly property bool pointed: index === root.cursor
            readonly property string refusal: root.panel.revision >= 0
                                              ? root.panel.refusal(symbol.id, modelData.form) : ""
            readonly property string formName: symbol.formName(modelData.form)
            readonly property string key: root.keyOf(symbol, modelData.form, modelData.amount)
            readonly property color paper: pointed || active
                                           ? Qt.tint(Theme.surface, Qt.alpha(Theme.accentInk, 0.15))
                                           : Theme.surface

            objectName: "found-" + index
            width: root.width
            height: Theme.scaled(44) + 8
            focusPolicy: Qt.NoFocus
            hoverEnabled: true
            opacity: refusal.length > 0 ? 0.45 : 1
            Accessible.role: Accessible.ListItem
            Accessible.name: formName
            Accessible.description: refusal
            onClicked: root.chosen(symbol, modelData.form, modelData.amount)
            onHoveredChanged: hovered ? root.rested(row, symbol, modelData.form, modelData.amount) : root.passed(row)

            HoverHandler { cursorShape: Qt.PointingHandCursor }

            background: Rectangle {
                radius: 7
                color: row.paper
                border.width: 1
                border.color: row.pointed ? Theme.accentInk : row.hovered ? Theme.faint : "transparent"
            }
            contentItem: Item {
                PalettePicture {
                    id: picture

                    x: 4
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.scaled(76)
                    height: Theme.scaled(44)
                    symbol: row.symbol
                    form: row.modelData.form
                    amount: row.modelData.amount > 0 ? row.modelData.amount : row.symbol.amount
                    paper: row.paper
                    mark: row.active ? Theme.accentInk : Theme.ink
                }
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: picture.right
                    anchors.leftMargin: 9
                    anchors.right: keys.left
                    anchors.rightMargin: 6

                    Text {
                        width: parent.width
                        text: root.marked(row.formName)
                              + (row.modelData.amount > 0
                                 ? " " + row.symbol.amountText(row.modelData.amount) : "")
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.scaled(14)
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                        color: Theme.ink
                    }
                    PlainLabel {
                        readonly property string by: row.modelData.by

                        width: parent.width
                        text: row.modelData.where
                              + (by.length > 0 && row.formName.toLowerCase().indexOf(by) < 0
                                 ? " · " + qsTranslate("EffectsPalette", "also “%1”").arg(by)
                                 : row.formName !== row.symbol.name
                                   && row.formName.indexOf(row.symbol.name) !== 0
                                   ? " · " + row.symbol.name : "")
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                        color: Theme.inkSoft
                    }
                }
                PaletteKey {
                    id: keys

                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.pointed ? qsTranslate("EffectsPalette", "Enter")
                                      : row.symbol.form === "" && row.key.length === 1 ? row.key : ""
                }
            }
        }
    }

    Repeater {
        model: root.others

        Item {
            id: other

            required property var modelData

            width: root.width
            height: said.height + 21

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }
            PaletteSign {
                x: 8 + (Theme.scaled(26) - width) / 2
                anchors.verticalCenter: parent.verticalCenter
                sign: other.modelData.sign
                color: Theme.inkSoft
            }
            Column {
                id: said

                y: 11
                x: 8 + Theme.scaled(26) + 12
                width: parent.width - x - 8

                PlainLabel {
                    width: parent.width
                    text: other.modelData.name
                    font.pixelSize: Theme.scaled(14)
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    color: Theme.ink
                }
                PlainLabel {
                    width: parent.width
                    text: other.modelData.says
                    font.pixelSize: Theme.fontBody
                    wrapMode: Text.Wrap
                    color: Theme.inkSoft
                }
            }
        }
    }

    PlainLabel {
        objectName: "nothingFound"
        width: parent.width
        visible: root.hits.length === 0 && root.others.length === 0
        topPadding: 14
        leftPadding: 6
        rightPadding: 6
        text: qsTranslate("EffectsPalette",
                          "Nothing is called “%1”. Try what it does, such as “mute” or “stretch”, or its sign, such as “tr” or “P.M.”.")
                  .arg(root.text)
        font.pixelSize: Theme.scaled(14)
        wrapMode: Text.Wrap
        color: Theme.inkSoft
    }
}
