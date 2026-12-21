// SPDX-License-Identifier: AGPL-3.0-or-later
// A handle on a frequency display that is dragged across it to move a split of
// the sound into bands (the multiband's crossovers, ADR-0450; the saturation's
// splits, ADR-0465): one gesture, held by the view's editor (a HandleEditor),
// heard while it is dragged and one undo step when let go; the wheel and the
// arrows nudge it by a semitone (a tenth of it with Shift), Escape gives a drag
// back, and a double click or Return types its frequency ("250", "2k", "A4").
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    /// The editor of the view, whose handle this is (a HandleEditor).
    required property var handles
    /// The effect's editor, which writes the frequency in its units.
    required property EffectEditor editor
    /// The display the handle stands over (an Item in which it is placed).
    required property Item display
    /// The handle's number in `handles`, and the place of its parameter.
    required property int handle
    required property int place
    /// Where it stands across the display, as a share of its width, and its
    /// frequency in Hz.
    required property real shareX
    required property real hertz
    /// The digit on it.
    required property string label
    property color tint: Theme.accent
    /// Whether the saturation or the multiband hears it at all.
    property bool heard: true
    readonly property string valueText: editor.formatValue(place, hertz)
    property bool typing: false

    visible: handles.active && heard
    enabled: handles.active && heard
    x: shareX * display.width - width / 2
    y: 8
    width: 16
    height: 16
    radius: 8
    z: 3
    color: grip.pressed ? tint : Theme.surface
    border.width: activeFocus ? 2 : 1.5
    border.color: activeFocus ? Theme.accentInk : tint
    activeFocusOnTab: visible
    Accessible.role: Accessible.Slider
    Accessible.description: qsTr("Drag it left or right, or use the arrows or the wheel; Enter types a frequency")

    Text {
        anchors.centerIn: parent
        text: root.label
        textFormat: Text.PlainText
        font.pixelSize: 9
        font.weight: Font.DemiBold
        color: grip.pressed ? Theme.accentText : root.tint
        Accessible.ignored: true
    }

    // Its frequency beside it while it is held or pointed at.
    Rectangle {
        visible: !root.typing && (grip.pressed || grip.containsMouse || root.activeFocus)
        x: root.x + root.width + width + 4 > root.display.width ? -width - 4 : root.width + 4
        y: -2
        width: readout.implicitWidth + 10
        height: readout.implicitHeight + 4
        radius: Theme.radiusSmall
        color: Theme.surface
        border.width: 1
        border.color: Theme.line
        Accessible.ignored: true

        Text {
            id: readout

            anchors.centerIn: parent
            text: root.valueText
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.ink
        }
    }

    // Its frequency typed; Enter puts it in the song, Escape gives it up.
    Loader {
        active: root.typing
        visible: active
        x: root.x + root.width + 124 > root.display.width ? -124 : root.width + 4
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
                if (root.handles.typeValue(root.handle, text)) {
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

    MouseArea {
        id: grip

        property real offset

        anchors.fill: parent
        anchors.margins: -4
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        onPressed: mouse => {
            root.forceActiveFocus();
            root.handles.grab(root.handle);
            const at = mapToItem(root.display, mouse.x, mouse.y);
            offset = root.shareX * root.display.width - at.x;
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return;
            const at = mapToItem(root.display, mouse.x, mouse.y);
            root.handles.move(root.handle, (at.x + offset) / root.display.width, 0);
        }
        onReleased: root.handles.release(root.handle)
        onCanceled: root.handles.cancel(root.handle)
        onDoubleClicked: root.typing = true
    }

    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            root.handles.nudge(root.handle, event.angleDelta.y / 120,
                               (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
            event.accepted = true;
        }
    }

    Keys.onPressed: event => {
        const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
        switch (event.key) {
        case Qt.Key_Left:
        case Qt.Key_Down:
            root.handles.nudge(root.handle, -1, fine);
            break;
        case Qt.Key_Right:
        case Qt.Key_Up:
            root.handles.nudge(root.handle, 1, fine);
            break;
        case Qt.Key_Escape:
            root.handles.cancel(root.handle);
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            root.typing = true;
            break;
        default:
            return;
        }
        event.accepted = true;
    }
}
