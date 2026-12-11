// SPDX-License-Identifier: AGPL-3.0-or-later
// The macros of one effect as a row of compact knobs (ADR-0413, ADR-0417): on
// its card, and the first section of its full view. Each moves several
// parameters at once; its position is read from them, so the card and the
// full view never disagree. Pointing at one (or focusing it) lights what it
// moves in the open full view.
import QtQuick
import Ghostnote.App

Row {
    id: root

    required property EffectChainEditor editor
    /// The macros as the editor gives them (the card's `macros` role).
    required property var macros
    /// The track's hue, or the accent on a bus.
    property color tint: Theme.accent

    spacing: 4

    Repeater {
        model: root.macros.length

        delegate: Knob {
            id: knob

            required property int index
            readonly property var macro: root.macros[index] ?? ({})
            /// The pointer is over it, or the keyboard is on it.
            readonly property bool pointed: knob.hovered || knob.activeFocus

            objectName: "effectMacro"
            compact: true
            editor: root.editor
            parameter: knob.macro
            value: knob.macro.position ?? 0
            tint: root.tint
            onPointedChanged: root.editor.lightMacro(knob.macro.effectId ?? 0,
                                                     knob.pointed ? (knob.macro.macroPlace ?? -1) : -1)
        }
    }
}
