// SPDX-License-Identifier: AGPL-3.0-or-later
// The view of an effect without a graph of its own: one small drawing of what
// it does, edge to edge, with a handle on it. Dragged as the knobs are (heard
// at once, one undo step when let go, Shift for fine, Escape gives back); from
// the keyboard Tab reaches the handle and the arrows and the wheel move it.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// Not used: the drawing has no live level, but every view takes the
    /// window's meters and the chain's point alike.
    property MeterHub meters: null
    property string chainPoint
    /// The track's hue, or the accent on a bus.
    property color tint: Theme.accent
    /// The drawing alone, for a small place; it is all this view ever is.
    property bool compact: false
    /// The parameter whose handle the host lights, -1 for none.
    property int litHandle: -1
    /// The parameter of the handle under the pointer or held, -1 for none.
    readonly property int touchedPlace: grip.pressed || grip.containsMouse ? shape.place : -1
    /// Whether the open effect has a drawing.
    readonly property bool draws: shape.draws

    readonly property color lineColour: root.editor.openBypassed ? Theme.faint : root.tint

    /// The name of the parameter at `place`, as the window writes it.
    function nameOf(place) {
        for (const section of root.editor.openSections) {
            for (const parameter of section.parameters) {
                if (parameter.place === place)
                    return parameter.name;
            }
        }
        return "";
    }
    function valueText(place, value) {
        return place < 0 ? "" : qsTr("%1 %2").arg(root.nameOf(place))
                                    .arg(root.editor.formatValue(place, value));
    }
    function within(value, low, high) {
        return Math.max(low, Math.min(high, value));
    }

    implicitHeight: 130
    Accessible.role: Accessible.Grouping
    Accessible.name: root.editor.openName

    HeldDrag {
        held: shape.held
        onEscaped: shape.cancel()
    }

    EffectShape {
        id: shape

        objectName: "effectShape"
        anchors.fill: parent
        editor: root.editor
        grid: Theme.line
        faint: Qt.alpha(Theme.inkSoft, 0.4)
        wave: root.lineColour
        fill: Qt.alpha(root.lineColour, 0.18)
        thickness: 2
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("What %1 does").arg(root.editor.openName)
    }

    Rectangle {
        id: handle

        opacity: enabled ? 1 : 0
        readonly property bool lit: root.litHandle >= 0
                                    && (root.litHandle === shape.xPlace
                                        || root.litHandle === shape.yPlace)
        readonly property bool hot: grip.pressed || grip.containsMouse || activeFocus || lit
        readonly property string text: {
            const main = shape.place === shape.yPlace ? root.valueText(shape.yPlace, shape.yValue)
                                                      : root.valueText(shape.xPlace, shape.xValue);
            if (shape.xPlace < 0 || shape.yPlace < 0 || shape.xPlace === shape.yPlace)
                return main;
            const other = shape.place === shape.yPlace ? root.valueText(shape.xPlace, shape.xValue)
                                                       : root.valueText(shape.yPlace, shape.yValue);
            return qsTr("%1, %2").arg(main).arg(other);
        }

        objectName: "effectShapeHandle"
        visible: shape.handleShown
        enabled: shape.handleShown
        x: root.within(shape.handleX * root.width - width / 2, 0, Math.max(0, root.width - width))
        y: root.within(shape.handleY * root.height - height / 2, 0, Math.max(0, root.height - height))
        width: 13
        height: 13
        radius: width / 2
        color: hot ? Theme.ink : Theme.surface
        border.width: 2
        border.color: hot ? Theme.ink : root.lineColour
        activeFocusOnTab: visible
        Accessible.role: Accessible.Slider
        Accessible.name: text
        Accessible.description: qsTr("Drag it on the drawing, or use the arrows or the wheel")

        MouseArea {
            id: grip

            property point start

            anchors.fill: parent
            anchors.margins: -5
            hoverEnabled: true
            preventStealing: true
            cursorShape: shape.xPlace >= 0 && shape.yPlace >= 0 ? Qt.SizeAllCursor
                                                                : Qt.SizeHorCursor
            onPressed: mouse => {
                handle.forceActiveFocus();
                // Measured on the view: the handle moves as it is dragged.
                start = mapToItem(root, mouse.x, mouse.y);
                shape.grab();
            }
            onPositionChanged: mouse => {
                if (!pressed)
                    return;
                const at = mapToItem(root, mouse.x, mouse.y);
                shape.drag(at.x - start.x, at.y - start.y,
                           (mouse.modifiers & Qt.ShiftModifier) !== 0);
            }
            onReleased: shape.release()
            onCanceled: shape.cancel()
        }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                shape.nudge(0, event.angleDelta.y / 120,
                            (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                event.accepted = true;
            }
        }

        Keys.onPressed: event => {
            const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
            switch (event.key) {
            case Qt.Key_Left:
                shape.nudge(-1, 0, fine);
                break;
            case Qt.Key_Right:
                shape.nudge(1, 0, fine);
                break;
            case Qt.Key_Down:
                shape.nudge(0, -1, fine);
                break;
            case Qt.Key_Up:
                shape.nudge(0, 1, fine);
                break;
            default:
                return;
            }
            event.accepted = true;
        }
    }

    // Its values beside it while it is held, pointed at or focused.
    Rectangle {
        visible: handle.visible && (grip.pressed || grip.containsMouse || handle.activeFocus)
        x: {
            const right = handle.x + handle.width + 4;
            return root.within(right + width > root.width ? handle.x - width - 4 : right, 0,
                               Math.max(0, root.width - width));
        }
        y: root.within(handle.y + handle.height / 2 - height / 2, 0,
                       Math.max(0, root.height - height))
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
            text: handle.text
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.ink
        }
    }
}
