// SPDX-License-Identifier: AGPL-3.0-or-later
// A label that renders its text as plain characters, never as styled or rich
// text: used wherever text comes from a file, the network or the player. One
// that is cut says its whole text in a tip when the pointer rests on it.
import QtQuick
import QtQuick.Controls

Label {
    id: root

    /// Off where something else says the text already, or the label has a tip
    /// of its own.
    property bool tells: true
    /// What says the whole text. Labels are made in numbers, so it is there
    /// only while the label is cut.
    property Item teller: null

    function tellWhole(): void {
        const due = root.truncated && root.tells;
        if (due && root.teller === null) {
            root.teller = Qt.createComponent("CutTip.qml").createObject(root);
        } else if (!due && root.teller !== null) {
            root.teller.destroy();
            root.teller = null;
        }
    }

    textFormat: Text.PlainText
    onTruncatedChanged: root.tellWhole()
    onTellsChanged: root.tellWhole()
}
