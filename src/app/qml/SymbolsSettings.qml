// SPDX-License-Identifier: AGPL-3.0-or-later
// How a guitar's symbols are drawn and coloured (ADR-0476), in Settings: every
// one in a row to look at, the palettes, and each symbol with its drawings and
// its colour. A symbol drawn one way has only a colour.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property SymbolPreferences preferences
    readonly property var symbols: preferences.symbols
    readonly property var palettes: preferences.palettes
    readonly property var inForce: palettes.find(entry => entry.id === preferences.palette) ?? null

    spacing: 12

    /// The row of the symbol with this id, to scroll to.
    function rowOf(id: string): Item {
        const index = symbols.findIndex(entry => entry.id === id);
        return index < 0 ? null : rows.itemAt(index);
    }

    function askColour(symbol: string, from: color) {
        colourDialog.symbol = symbol;
        colourDialog.selectedColor = from;
        colourDialog.open();
    }

    ColorDialog {
        id: colourDialog

        property string symbol

        title: qsTr("Colour of the symbol")
        onAccepted: root.preferences.setColour(symbol, selectedColor.toString())
    }

    SymbolSample {
        objectName: "symbolsPreview"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(Theme.scaled(96), Math.max(Theme.scaled(52), width / 10))
        drawings: root.preferences.state ? root.preferences.state.symbolDrawings : ""
        colours: root.preferences.state ? root.preferences.state.symbolColours : ""
        paper: Theme.page
        ink: Theme.pageInk
        staff: Theme.pageStaff
        Accessible.role: Accessible.Graphic
        Accessible.name: qsTr("Every symbol as it is drawn now")
    }

    PlainLabel {
        text: qsTr("Colour palette")
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
        color: Theme.ink
    }

    Flow {
        id: paletteCards

        Layout.fillWidth: true
        spacing: 6
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("Colour palette")

        function step(from: int, delta: int) {
            const next = cards.itemAt((from + delta + cards.count) % cards.count);
            next.forceActiveFocus(Qt.TabFocusReason);
            next.clicked();
        }

        Repeater {
            id: cards

            model: root.palettes.length

            AbstractButton {
                id: card

                required property int index
                readonly property var entry: root.palettes[index] ?? ({})
                readonly property bool chosen: entry.id === root.preferences.palette

                objectName: "symbolPalette-" + entry.id
                implicitWidth: Math.ceil(cardRow.implicitWidth) + 20
                implicitHeight: Theme.control
                hoverEnabled: true
                focusPolicy: chosen || (root.inForce === null && index === 0) ? Qt.TabFocus
                                                                              : Qt.NoFocus
                Accessible.role: Accessible.RadioButton
                Accessible.name: entry.name ?? ""
                Accessible.description: entry.about ?? ""
                Accessible.checked: chosen
                onClicked: root.preferences.usePalette(entry.id)
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                Keys.onLeftPressed: paletteCards.step(index, -1)
                Keys.onUpPressed: paletteCards.step(index, -1)
                Keys.onRightPressed: paletteCards.step(index, 1)
                Keys.onDownPressed: paletteCards.step(index, 1)
                Keys.onDeletePressed: if (entry.own)
                    root.preferences.removePalette(entry.id)

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: card.chosen ? Theme.accentWash : card.hovered ? Theme.hover : "transparent"
                    border.width: card.visualFocus || card.chosen ? 2 : 1
                    border.color: card.visualFocus || card.chosen ? Theme.accentInk : Theme.line
                }
                contentItem: Item {
                    Row {
                        id: cardRow

                        anchors.centerIn: parent
                        spacing: 8

                        PlainLabel {
                            anchors.verticalCenter: parent.verticalCenter
                            text: card.entry.name ?? ""
                            font.pixelSize: Theme.fontBody
                            color: card.chosen ? Theme.accentInk : Theme.ink
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: dots.width + 8
                            height: dots.height + 8
                            radius: height / 2
                            color: Theme.page

                            Row {
                                id: dots

                                anchors.centerIn: parent
                                spacing: 3

                                Repeater {
                                    model: card.entry.colours ?? []

                                    Rectangle {
                                        required property string modelData

                                        width: 8
                                        height: 8
                                        radius: 4
                                        color: SymbolPreferences.shown(modelData, Theme.page, Theme.pageInk)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8

        Label {
            objectName: "symbolPaletteAbout"
            Layout.fillWidth: true
            text: root.inForce !== null ? root.inForce.about
                                        : qsTr("Your own mix of colours. Give it a name to keep it.")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            wrapMode: Text.Wrap
        }
        Field {
            id: paletteName

            objectName: "symbolPaletteName"
            Layout.preferredWidth: Theme.scaled(150)
            visible: root.inForce === null
            maximumLength: 24
            placeholderText: qsTr("Name of your palette")
            Accessible.name: placeholderText
            onAccepted: {
                if (root.preferences.keepPalette(text))
                    clear();
            }
        }
        TextButton {
            objectName: "symbolPaletteKeep"
            visible: root.inForce === null
            enabled: paletteName.text.trim().length > 0
            text: qsTr("Keep palette")
            onClicked: paletteName.accepted()
        }
        TextButton {
            objectName: "symbolPaletteRemove"
            visible: root.inForce !== null && root.inForce.own
            text: qsTr("Delete palette")
            onClicked: root.preferences.removePalette(root.inForce.id)
        }
    }

    Repeater {
        id: rows

        model: root.symbols.length

        ColumnLayout {
            id: row

            required property int index
            readonly property var symbol: root.symbols[index]

            objectName: "symbolRow-" + symbol.id
            Layout.fillWidth: true
            spacing: 6

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Theme.line
                opacity: 0.55
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                PlainLabel {
                    Layout.fillWidth: true
                    text: row.symbol.title
                    font.pixelSize: Theme.fontBody
                    color: Theme.ink
                    elide: Text.ElideRight
                }
                IconButton {
                    objectName: "symbolReset-" + row.symbol.id
                    visible: !row.symbol.isDefault
                    iconPath: Icons.undo
                    tip: qsTr("Reset %1").arg(row.symbol.title)
                    onClicked: root.preferences.reset(row.symbol.id)
                }
                SymbolSwatches {
                    preferences: root.preferences
                    symbol: row.symbol
                    onOtherRequested: (symbol, from) => root.askColour(symbol, from)
                }
            }
            SymbolTiles {
                Layout.fillWidth: true
                visible: row.symbol.drawings.length > 0
                preferences: root.preferences
                symbol: row.symbol
            }
        }
    }

    TextButton {
        objectName: "symbolsResetAll"
        Layout.topMargin: 4
        enabled: !root.preferences.isDefault
        text: qsTr("Reset every symbol")
        onClicked: root.preferences.resetAll()
    }
}
