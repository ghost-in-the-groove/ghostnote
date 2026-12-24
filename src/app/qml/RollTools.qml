// SPDX-License-Identifier: AGPL-3.0-or-later
// How the notes of a fretted instrument are seen (ADR-0487): with its aids or
// as in any piano roll, and by keys or by strings. Nothing for an instrument
// without frets.
import QtQuick
import Ghostnote.App

Row {
    id: root

    property RollState roll: null
    property NotesLaneView lane: null
    /// The icon of the caret's track, which says what it is.
    property string icon
    property int tight: (parent as HeadTools)?.tight ?? 0
    readonly property bool shown: lane?.fretted ?? false
    readonly property real bare: guitar.bare + (rows.shown ? spacing + rows.bare : 0)
    readonly property real wordRoom: guitar.wordRoom + (rows.shown ? rows.wordRoom : 0)

    visible: shown
    spacing: 5

    HeadTool {
        id: guitar

        readonly property string name: {
            const names = { bass: qsTr("Bass"), ukulele: qsTr("Ukulele"), banjo: qsTr("Banjo"),
                            mandolin: qsTr("Mandolin"), lute: qsTr("Lute"), shamisen: qsTr("Shamisen") };
            const kind = Object.keys(names).find(each => root.icon.includes(each));
            return kind ? names[kind] : qsTr("Guitar");
        }

        objectName: "rollGuitar"
        tight: root.tight
        path: Icons.pick
        text: name
        tip: qsTr("%1 view: strings, frets, hand and technique. Without it, a plain piano roll").arg(name)
        checked: root.roll?.guitar ?? true
        Accessible.role: Accessible.CheckBox
        Accessible.checked: checked
        Accessible.name: qsTr("%1 view").arg(name)
        onClicked: root.roll?.show("guitar", !checked)
    }

    HeadChoice {
        id: rows

        objectName: "rollRows"
        shown: guitar.checked
        tight: root.tight
        labels: [qsTr("Keys"), qsTr("Strings")]
        symbols: [Icons.keyboardKeys, Icons.strings]
        hints: [qsTr("A row for each pitch, beside the keyboard"), qsTr("A row for each string, with its frets")]
        currentIndex: root.roll?.strings ? 1 : 0
        onActivated: index => root.roll?.put("view", index === 1 ? "strings" : "keys", "keys")
    }
}
