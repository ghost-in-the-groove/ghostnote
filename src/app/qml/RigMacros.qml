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
    readonly property int cellWidth: 76 + 6
    readonly property int cellHeight: 84 + 6
    /// How many columns the macros need for the height there is.
    readonly property int columns: Math.max(1, Math.ceil(editor.macros.length * cellHeight / Math.max(cellHeight, height - 12)))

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
            model: root.editor.macros

            delegate: Knob {
                id: knob

                required property var modelData
                /// The pointer is over it, or the keyboard is on it.
                readonly property bool pointed: knob.hovered || knob.activeFocus

                objectName: "rigMacro"
                editor: root.editor
                parameter: knob.modelData
                value: knob.modelData.position ?? 0
                tint: root.tint
                onPointedChanged: root.editor.lightRigMacro(knob.pointed ? knob.modelData.slot : -1)
            }
        }
    }
}
