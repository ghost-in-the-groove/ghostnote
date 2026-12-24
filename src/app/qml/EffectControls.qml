// SPDX-License-Identifier: AGPL-3.0-or-later
// A page of the open effect's controls (ADR-0484): rows that fill the width,
// as many as its longest page has, so that nothing moves from page to page.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// Which page of EffectEditor.openPages.
    property int page: 0
    property color tint: Theme.accent
    property bool small: false
    /// The parameter of the drawing's handle under the pointer, -1 for none.
    property int lit: -1
    /// The parameter under the pointer, -1 for none.
    property int pointed: -1
    /// The height of every page: the most rows any of them has.
    readonly property int rows: editor.openPages.reduce((most, one) => Math.max(most, one.rows), 1)
    readonly property int rowHeight: Theme.scaled(small ? 56 : 76)
    readonly property int gap: small ? 2 : 6
    readonly property var shown: editor.openPages.length > page ? editor.pageRows(page) : [] // -1: no band

    implicitHeight: rows * (rowHeight + gap) - gap

    Column {
        width: parent.width
        spacing: root.gap
        Repeater {
            model: root.shown
            Row {
                id: line
                required property var modelData
                readonly property real parts: modelData.reduce((sum, p) => sum + share(p), 0)
                function share(p: var): real {
                    const n = p.shapes ? 0 : (p.choices ?? []).length;
                    return n === 0 ? 1 : n > 4 ? 1.5 : 2;
                }
                width: root.width
                height: root.rowHeight
                spacing: 4
                Repeater {
                    model: line.modelData
                    EffectCell {
                        required property var modelData
                        width: (line.width - 4 * (line.modelData.length - 1)) * line.share(modelData) / line.parts
                        height: line.height
                        editor: root.editor
                        parameter: modelData
                        tint: root.tint
                        small: root.small
                        lit: root.lit >= 0 && root.lit === place
                        onPointedChanged: {
                            if (pointed)
                                root.pointed = place;
                            else if (root.pointed === place)
                                root.pointed = -1;
                        }
                    }
                }
            }
        }
    }
}
