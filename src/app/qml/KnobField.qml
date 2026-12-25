// SPDX-License-Identifier: AGPL-3.0-or-later
// The value of a knob typed as its units are written ("-6 dB", "2k", "A4",
// "1/8."): made over the knob's value on a double click or Return, gone once
// kept, left or escaped (Knob.qml).
import QtQuick
import Ghostnote.App

Field {
    id: root

    required property Knob knob
    property bool wrong: false

    objectName: "knobField"
    implicitHeight: 24
    font.pixelSize: Theme.fontSmall
    horizontalAlignment: TextInput.AlignHCenter
    text: knob.valueText
    color: wrong ? Theme.dangerInk : Theme.ink
    Accessible.name: qsTr("%1, type a value").arg(knob.parameter.name)
    onTextEdited: wrong = false
    onAccepted: {
        // Unchanged, it is the value rounded: nothing to write.
        if (text === knob.valueText) {
            knob.closeTyping(true);
            return;
        }
        const v = knob.editor.parseValue(knob.place, text);
        if (isNaN(v)) {
            wrong = true;
            return;
        }
        knob.editor.commit(knob.place, v);
        knob.closeTyping(true);
    }
    onActiveFocusChanged: {
        if (!activeFocus)
            knob.closeTyping(false);
    }
    Keys.onEscapePressed: knob.closeTyping(true)
}
