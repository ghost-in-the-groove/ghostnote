// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawings of a symbol to choose from, each shown as the score would draw
// it (ADR-0476). Tab goes to the chosen one and the arrows from one to the
// next.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Flow {
    id: root

    required property SymbolPreferences preferences
    /// The symbol: an entry of `preferences.symbols`.
    required property var symbol

    spacing: 6
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Drawing: %1").arg(symbol.title ?? "")

    function step(from: int, delta: int) {
        const next = tiles.itemAt((from + delta + tiles.count) % tiles.count);
        next.forceActiveFocus(Qt.TabFocusReason);
        next.clicked();
    }

    Repeater {
        id: tiles

        // Their number: a choice made keeps the tiles, and the keyboard on
        // them.
        model: (root.symbol.drawings ?? []).length

        AbstractButton {
            id: tile

            required property int index
            readonly property var drawing: root.symbol.drawings[index] ?? ({})
            readonly property bool chosen: drawing.id === root.symbol.drawing

            objectName: "symbolDrawing-" + root.symbol.id + "-" + drawing.id
            implicitWidth: Theme.scaled(108)
            implicitHeight: sample.height + name.implicitHeight + 13
            hoverEnabled: true
            focusPolicy: chosen || activeFocus ? Qt.TabFocus : Qt.NoFocus
            Accessible.role: Accessible.RadioButton
            Accessible.name: drawing.name ?? ""
            Accessible.checked: chosen
            onClicked: root.preferences.setDrawing(root.symbol.id, drawing.id)
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            Keys.onLeftPressed: root.step(index, -1)
            Keys.onUpPressed: root.step(index, -1)
            Keys.onRightPressed: root.step(index, 1)
            Keys.onDownPressed: root.step(index, 1)

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: tile.chosen ? Theme.accentWash : tile.hovered ? Theme.hover : "transparent"
                border.width: tile.visualFocus || tile.chosen ? 2 : 1
                border.color: tile.visualFocus || tile.chosen ? Theme.accentInk : Theme.line
            }
            contentItem: Item {
                SymbolSample {
                    id: sample

                    x: 3
                    y: 3
                    width: parent.width - 6
                    height: Theme.scaled(56)
                    symbol: root.symbol.id ?? ""
                    drawing: tile.drawing.id ?? ""
                    colours: root.preferences.state ? root.preferences.state.symbolColours : ""
                    paper: Theme.page
                    ink: Theme.pageInk
                    staff: Theme.pageStaff
                }
                PlainLabel {
                    id: name

                    anchors.top: sample.bottom
                    anchors.topMargin: 4
                    width: parent.width
                    text: tile.drawing.name ?? ""
                    font.pixelSize: Theme.fontSmall
                    color: tile.chosen ? Theme.accentInk : Theme.ink
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
            }
        }
    }
}
