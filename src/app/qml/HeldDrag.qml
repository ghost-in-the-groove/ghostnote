// SPDX-License-Identifier: AGPL-3.0-or-later
// What takes a drag back: while the hand holds something, Escape gives it up
// wherever the keyboard is, and an undo or a redo of `history` is told before it
// happens. Nothing of it exists while nothing is held, so that Escape stays free
// for everything else.
import QtQuick

Loader {
    id: root

    /// Whether the hand holds what escaped() is to give up.
    property bool held: false
    /// An editor or a document that says historyStepping(), or none. An editor says it
    /// before another song shows too.
    property QtObject history: null

    signal escaped()
    signal stepping()

    active: held
    sourceComponent: Item {
        Shortcut {
            sequence: "Escape"
            onActivated: root.escaped()
        }
        Connections {
            target: root.history
            function onHistoryStepping() { root.stepping(); }
        }
    }
}
