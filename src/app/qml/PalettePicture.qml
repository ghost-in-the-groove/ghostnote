// SPDX-License-Identifier: AGPL-3.0-or-later
// What a symbol looks like in the score: a few beats with it on, or its sign
// when it opens something or breaks the line.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property PanelSymbolState symbol
    property string form
    property int amount: 0
    /// What it lies on: opaque, for it clears the lines behind the numbers.
    property color paper: Theme.surface
    property color notes: Theme.inkSoft
    property color staff: Theme.faint
    property color mark: Theme.ink
    property real signSide: Theme.scaled(24)
    /// The size it is painted at, scaled to its own: painting takes long, and
    /// one held while a panel's edge moves is painted once.
    property size drawn: Qt.size(width, height)
    /// It has a sample; else its sign stands for it. Not the sample's `visible`,
    /// which is false for all of them while the panel is hidden.
    readonly property bool painted: sample.draws(symbol)

    implicitHeight: heightFor(width)

    function heightFor(wide: real): real {
        return Math.round(wide * 6.4 / 11);
    }

    PanelSample {
        id: sample

        width: root.drawn.width
        height: root.drawn.height
        scale: width > 0 ? root.width / width : 1
        transformOrigin: Item.TopLeft
        visible: root.painted
        symbol: root.symbol
        form: root.form
        amount: root.amount
        paper: root.paper
        notes: root.notes
        staff: root.staff
        mark: root.mark
    }
    Loader {
        anchors.centerIn: parent
        active: !root.painted
        sourceComponent: PaletteSign {
            readonly property string drawn: root.symbol.formSign(root.form)

            sign: drawn
            color: root.mark
            iconSide: drawn.charAt(0) === "d" ? root.signSide * 1.5 : root.signSide
            letters: Theme.scaled(16)
        }
    }
}
