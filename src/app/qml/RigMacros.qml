// SPDX-License-Identifier: AGPL-3.0-or-later
// A rig's macros as knobs beside its strip (ADR-0441, section 3), the slots in
// use in the order of their slots, each named. Turned, one is heard at once and
// is one undo step when it is let go, written into the snapshot shown when one
// is shown. Pointing at one lights the knobs of the open block it moves.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property RigEditor editor
    /// The track's hue.
    property color tint: Theme.accent

    /// The room a knob takes: its width and its height with the space after it.
    property real knobHeight: 54
    readonly property int cellWidth: 52 + 6
    readonly property real cellHeight: knobHeight + 6
    /// How many columns the macros need for the height there is: as many rows
    /// as fit, the rest beside them.
    readonly property int rows: Math.max(1, Math.floor((height - 12) / cellHeight))
    readonly property int columns: Math.max(1, Math.ceil(editor.macros.length / rows))

    implicitWidth: columns * cellWidth + 16

    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Macros")

    Rectangle {
        width: 1
        height: parent.height - 16
        y: 8
        color: Theme.line
    }

    Grid {
        x: 12
        y: 8
        columns: root.columns
        columnSpacing: 6
        rowSpacing: 6

        Repeater {
            // By their number: a macro turned keeps its knob, and the keyboard.
            model: root.editor.macros.length

            // The rows take the tallest, a name of two lines.
            onItemAdded: (index, item) => root.knobHeight = Math.max(root.knobHeight, item.implicitHeight)

            delegate: Knob {
                id: knob

                required property int index
                readonly property var macro: root.editor.macros[index] ?? ({})
                /// The pointer is over it, or the keyboard is on it.
                readonly property bool pointed: knob.hovered || knob.activeFocus

                objectName: "rigMacro"
                compact: true
                editor: root.editor
                parameter: knob.macro
                value: knob.macro.position ?? 0
                tint: root.tint
                onPointedChanged: root.editor.lightRigMacro(knob.pointed ? (knob.macro.slot ?? -1) : -1)
            }
        }
    }
}
