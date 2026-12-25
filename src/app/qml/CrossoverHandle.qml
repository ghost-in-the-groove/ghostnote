// SPDX-License-Identifier: AGPL-3.0-or-later
// A handle on a frequency display that is dragged across it to move a split of
// the sound into bands (the multiband's crossovers, ADR-0450; the saturation's
// splits, ADR-0465): one gesture, held by the view's editor (a HandleEditor),
// heard while it is dragged and one undo step when let go; the wheel and the
// arrows nudge it by a semitone (a tenth of it with Shift), Escape gives a drag
// back, and a double click or Return types its frequency ("250", "2k", "A4").
import QtQuick
import Ghostnote.App

PlotHandle {
    id: root

    /// The editor of the view, whose handle this is (a HandleEditor).
    required property var handles
    /// The effect's editor, which writes the frequency in its units.
    required property EffectEditor editor
    /// The handle's number in `handles`, and the place of its parameter.
    required property int handle
    required property int place
    /// Its frequency in Hz; `at.x` is where it stands across the display.
    required property real hertz
    /// Whether the saturation or the multiband hears it at all.
    property bool heard: true
    property bool typing: false

    shown: handles.active && heard
    y: 8
    z: 3
    valueText: editor.formatValue(place, hertz)
    // Its frequency beside it while it is held or pointed at.
    bubbleShown: !typing && (touched || activeFocus)
    bubbleY: -2
    onGrabbed: handles.grab(handle)
    onMoved: across => handles.move(handle, across, 0)
    onReleased: handles.release(handle)
    onCancelled: handles.cancel(handle)
    onDoubleClicked: typing = true
    onNudged: (across, up, fine) => handles.nudge(handle, across + up, fine)
    Accessible.description: qsTr("Drag it left or right, or use the arrows or the wheel; Enter types a frequency")
    Keys.onPressed: event => {
        if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
            return;
        typing = true;
        event.accepted = true;
    }

    // Its frequency typed; Enter puts it in the song, Escape gives it up.
    Loader {
        active: root.typing
        visible: active
        x: root.x + root.width + 124 > root.area.width ? -124 : root.width + 4
        y: -2
        z: 4
        sourceComponent: Field {
            objectName: "crossoverField"
            implicitWidth: 120
            text: root.valueText
            placeholderText: qsTr("2k or A4")
            Accessible.name: qsTr("Frequency, type a value")
            Component.onCompleted: {
                selectAll();
                forceActiveFocus();
            }
            onAccepted: {
                // Unchanged, it is the frequency rounded: nothing to write.
                if (text === root.valueText || root.handles.typeValue(root.handle, text)) {
                    root.typing = false;
                    root.forceActiveFocus();
                }
            }
            onActiveFocusChanged: {
                if (!activeFocus)
                    root.typing = false;
            }
            Keys.onEscapePressed: {
                root.typing = false;
                root.forceActiveFocus();
            }
        }
    }
}
