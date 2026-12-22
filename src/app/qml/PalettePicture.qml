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

    implicitHeight: Math.round(width * 6.4 / 11)

    PanelSample {
        id: sample

        anchors.fill: parent
        visible: draws(root.symbol)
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
        active: !sample.visible
        sourceComponent: PaletteSign {
            readonly property string drawn: root.symbol.formSign(root.form)

            sign: drawn
            color: root.mark
            iconSide: drawn.charAt(0) === "d" ? root.signSide * 1.5 : root.signSide
            letters: Theme.scaled(16)
        }
    }
}
