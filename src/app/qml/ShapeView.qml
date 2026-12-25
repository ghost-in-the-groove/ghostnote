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
    readonly property int touchedPlace: handle.touched ? shape.place : -1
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
        grid: Qt.alpha(Theme.line, root.enabled ? 1 : 0.35)
        faint: Qt.alpha(Theme.inkSoft, 0.4)
        wave: root.lineColour
        fill: Qt.alpha(root.lineColour, 0.18)
        thickness: 2
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("What %1 does").arg(root.editor.openName)
    }

    PlotHandle {
        id: handle

        readonly property bool hot: touched || activeFocus || lit

        objectName: "effectShapeHandle"
        area: root
        at: Qt.point(shape.handleX, shape.handleY)
        kept: true
        shown: shape.handleShown
        lit: root.litHandle >= 0
             && (root.litHandle === shape.xPlace || root.litHandle === shape.yPlace)
        width: 13
        height: 13
        radius: width / 2
        color: hot ? Theme.ink : Theme.surface
        border.width: 2
        border.color: hot ? Theme.ink : root.lineColour
        valueText: {
            const main = shape.place === shape.yPlace ? root.valueText(shape.yPlace, shape.yValue)
                                                      : root.valueText(shape.xPlace, shape.xValue);
            if (shape.xPlace < 0 || shape.yPlace < 0 || shape.xPlace === shape.yPlace)
                return main;
            const other = shape.place === shape.yPlace ? root.valueText(shape.xPlace, shape.xValue)
                                                       : root.valueText(shape.yPlace, shape.yValue);
            return qsTr("%1, %2").arg(main).arg(other);
        }
        cursor: shape.xPlace >= 0 && shape.yPlace >= 0 ? Qt.SizeAllCursor : Qt.SizeHorCursor
        reach: 5
        bubbleY: height / 2 - bubble.height / 2
        bubbleKept: true
        onGrabbed: shape.grab()
        // By how far the pointer went: the handle moves as it is dragged.
        onMoved: (across, down, byX, byY, modifiers) =>
                     shape.drag(byX, byY, (modifiers & Qt.ShiftModifier) !== 0)
        onReleased: shape.release()
        onCancelled: shape.cancel()
        onNudged: (across, up, fine) => shape.nudge(across, up, fine)
        Accessible.name: valueText
        Accessible.description: qsTr("Drag it on the drawing, or use the arrows or the wheel")
    }
}
