// SPDX-License-Identifier: AGPL-3.0-or-later
// The curve of a bend or of the whammy bar, drawn over what the note lasts:
// left to right the note, up (or down, for the bar) how far, with the fret and
// the note it sounds like at the right. A point is dragged; a click in the empty
// part adds one, and one dragged out of the drawing is gone (ADR-0477).
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Column {
    id: root

    required property SymbolPanel panel
    required property PanelSymbolState symbol

    readonly property bool down: symbol.id === "whammy"
    readonly property bool active: symbol.form.length > 0
    /// The curve of the score, and what it is while a point is dragged.
    readonly property var written: panel.revision >= 0 ? panel.curve(symbol.id) : []
    property var drawn: null
    readonly property var points: drawn ?? written
    /// Whether a point of it is under the hand.
    readonly property bool held: mouse.from !== null

    readonly property int most: 600
    readonly property int mostPoints: 8
    readonly property int apart: 3
    readonly property real unit: width / 300
    readonly property real leftEdge: 35
    readonly property real rightEdge: 234
    readonly property real topEdge: 9
    readonly property real step: 17
    readonly property real bottomEdge: topEdge + 6 * step
    readonly property int peak: points.reduce((top, point) => Math.max(top, point.cents), 0)

    spacing: 3

    function xOf(at: real): real {
        return (leftEdge + at / 100 * (rightEdge - leftEdge)) * unit;
    }
    function yOf(cents: real): real {
        return (down ? topEdge + cents / 100 * step : bottomEdge - cents / 100 * step) * unit;
    }
    function copy(): var {
        return points.map(point => ({
                    at: point.at,
                    cents: point.cents
                }));
    }
    // A curve that never leaves its place is none: its last point is lifted.
    function lifted(curve: var, index: int): var {
        if (!curve.some(point => point.cents > 0))
            (curve[index] ?? curve[curve.length - 1]).cents = 50;
        return curve;
    }
    function write(curve: var) {
        panel.setCurve(symbol.id, curve);
        drawn = null;
    }
    /// `curve` with its point `index` at `x`, `y` of the drawing.
    function moved(curve: var, index: int, x: real, y: real): var {
        let at = Math.round((x / unit - leftEdge) / (rightEdge - leftEdge) * 100);
        const eighth = Math.round(at / 12.5) * 12.5;
        if (Math.abs(at - eighth) < 2.6)
            at = Math.round(eighth);
        const cents = Math.round((down ? y / unit - topEdge : bottomEdge - y / unit) / step * 2) * 50;
        curve[index] = {
            at: index === 0 ? 0 : Math.max(curve[index - 1].at + apart,
                                           Math.min(curve[index + 1] ? curve[index + 1].at - apart : 100, at)),
            cents: Math.max(0, Math.min(most, cents))
        };
        return curve;
    }
    function isOut(x: real, y: real): bool {
        return y / unit < topEdge - 24 || y / unit > bottomEdge + 24 || x / unit > rightEdge + 34
                || x / unit < leftEdge - 24;
    }
    function drop(index: int) {
        if (index < 1 || points.length < 3)
            return;
        const curve = copy();
        curve.splice(index, 1);
        write(lifted(curve, curve.length - 1));
    }

    /// A point on the line, in the middle of its longest stretch.
    function add() {
        const curve = copy();
        let after = 0;
        curve.forEach((point, i) => {
            if (i > 0 && point.at - curve[i - 1].at > (curve[after]?.at ?? 0) - (curve[after - 1]?.at ?? 0))
                after = i;
        });
        const from = curve[after - 1];
        const to = curve[after];
        if (!from || curve.length >= mostPoints || to.at - from.at < 2 * apart)
            return;
        curve.splice(after, 0, {
            at: Math.round((from.at + to.at) / 2),
            cents: Math.round((from.cents + to.cents) / 100) * 50
        });
        write(curve);
        handles.itemAt(after)?.forceActiveFocus(Qt.TabFocusReason);
    }

    // What the curve does, in a sentence.
    readonly property string says: {
        if (points.length === 0)
            return "";
        const far = cents => (cents > 200 ? qsTr("%1 steps") : qsTr("%1 step"))
            .arg(symbol.amountText(cents).replace("−", ""));
        // The turns of the curve: where it goes from, and to.
        const turns = [];
        let from = points[0].cents;
        let held = false;
        for (const point of points.slice(1)) {
            if (point.cents === from) {
                held = true;
                continue;
            }
            const up = point.cents > from;
            const last = turns[turns.length - 1];
            if (last && last.up === up && !held)
                last.to = point.cents;
            else
                turns.push({
                    up: up,
                    from: from,
                    to: point.cents
                });
            held = false;
            from = point.cents;
        }
        const parts = [];
        const start = points[0].cents;
        if (start > 0)
            parts.push((down ? qsTr("starts %1 down") : qsTr("starts %1 up")).arg(far(start)));
        turns.forEach((turn, i) => {
            if (!turn.up)
                parts.push(turn.to === 0 ? qsTr("comes back") : (down ? qsTr("rises to %1") : qsTr("falls to %1")).arg(far(turn.to)));
            else if (turn.from > 0)
                parts.push((down ? qsTr("falls to %1") : qsTr("rises to %1")).arg(far(turn.to)));
            else if (i > 0 || start > 0)
                parts.push((down ? qsTr("falls again by %1") : qsTr("rises again by %1")).arg(far(turn.to)));
            else
                parts.push((down ? qsTr("falls by %1") : qsTr("rises by %1")).arg(far(turn.to)));
        });
        let text = parts.length > 1 ? qsTr("%1 and %2").arg(parts.slice(0, -1).join(", ")).arg(parts[parts.length - 1])
                                    : parts[0] ?? "";
        text = text.charAt(0).toUpperCase() + text.slice(1) + ".";
        const top = points.findIndex((point, i) => i > 0 && point.cents > points[i - 1].cents
                                     && !(points[i + 1]?.cents > point.cents));
        if (top > 0 && start === 0 && panel.seconds > 0)
            text += " " + qsTr("Gets there in %1 s.").arg((points[top].at / 100 * panel.seconds)
                                                          .toLocaleString(Qt.locale(), "f", 1));
        if (!down && panel.fret >= 0 && peak % 100 === 0 && peak > 0)
            text += " " + qsTr("At the top it sounds like fret %1.").arg(panel.fret + peak / 100);
        return text;
    }

    Rectangle {
        id: graph

        objectName: "curveGraph"
        width: parent.width
        height: (root.bottomEdge + 19) * root.unit
        radius: Theme.radiusSmall
        color: "transparent"
        border.width: activeFocus ? 2 : 0
        border.color: Theme.accentInk
        opacity: root.active || root.drawn ? 1 : 0.6
        activeFocusOnTab: true
        Accessible.role: Accessible.Grouping
        Accessible.focusable: true
        Accessible.name: root.down ? qsTr("Curve of the whammy bar") : qsTr("Curve of the bend")
        Accessible.description: qsTr("Enter adds a point; the arrows move the one chosen and Delete takes it out.")
        Keys.onReturnPressed: root.add()
        Keys.onEnterPressed: root.add()

        // The beats and their halves.
        Repeater {
            readonly property real tick: root.panel.quarters <= 1 ? 0.25 : 0.5

            model: root.panel.quarters > 0 ? Math.max(0, Math.ceil(root.panel.quarters / tick - 0.01) - 1) : 0

            Rectangle {
                required property int index
                readonly property real at: (index + 1) * (root.panel.quarters <= 1 ? 0.25 : 0.5)

                x: root.xOf(at / root.panel.quarters * 100)
                y: root.topEdge * root.unit
                width: 1
                height: 6 * root.step * root.unit
                color: at % 1 === 0 ? Theme.faint : Theme.line
            }
        }
        // A line for each semitone, with how far it is and what it sounds like.
        Repeater {
            model: 7

            Item {
                id: level

                required property int index
                readonly property int cents: index * 100
                readonly property bool reached: cents === root.peak
                // The half steps by it are written in its place.
                readonly property bool hidden: Math.abs(cents - root.peak) === 50

                y: root.yOf(cents)
                width: graph.width

                Rectangle {
                    x: root.xOf(0)
                    width: root.xOf(100) - x
                    height: 1
                    color: level.index === 0 ? Theme.inkSoft : Theme.line
                }
                PlainLabel {
                    visible: !level.hidden
                    anchors.verticalCenter: parent.top
                    anchors.right: parent.left
                    anchors.rightMargin: -(root.leftEdge - 11) * root.unit
                    text: level.cents === 0 ? "0" : root.symbol.amountText(level.cents)
                    font.pixelSize: Theme.fontSmall
                    font.weight: level.reached ? Font.DemiBold : Font.Normal
                    color: level.reached ? Theme.accentInk : Theme.inkSoft
                }
                PlainLabel {
                    anchors.verticalCenter: parent.top
                    x: (root.rightEdge + 7) * root.unit
                    text: (root.panel.fret >= 0 && !root.down ? (root.panel.fret + level.index) + "  " : "")
                          + root.panel.pitchAt((root.down ? -1 : 1) * level.index)
                    font.pixelSize: Theme.fontSmall
                    font.weight: level.reached ? Font.DemiBold : Font.Normal
                    color: level.reached ? Theme.accentInk : Theme.inkSoft
                }
            }
        }
        PlainLabel {
            visible: root.peak % 100 !== 0
            anchors.right: parent.left
            anchors.rightMargin: -(root.leftEdge - 11) * root.unit
            y: root.yOf(root.peak) - height / 2
            text: root.symbol.amountText(root.peak)
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.accentInk
        }

        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                strokeColor: "transparent"
                fillColor: Qt.alpha(Theme.accentInk, 0.13)

                PathPolyline {
                    path: root.points.length === 0 ? []
                          : [Qt.point(root.xOf(0), root.yOf(0)),
                             ...root.points.map(point => Qt.point(root.xOf(point.at), root.yOf(point.cents))),
                             Qt.point(root.xOf(100), root.yOf(root.points[root.points.length - 1].cents)),
                             Qt.point(root.xOf(100), root.yOf(0)), Qt.point(root.xOf(0), root.yOf(0))]
                }
            }
            ShapePath {
                strokeColor: Theme.accentInk
                strokeWidth: 2.2
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin

                PathPolyline {
                    path: root.points.map(point => Qt.point(root.xOf(point.at), root.yOf(point.cents)))
                }
            }
            // Held to the end of the note.
            ShapePath {
                readonly property var last: root.points[root.points.length - 1] ?? ({
                        at: 100,
                        cents: 0
                    })

                strokeColor: Theme.accentInk
                strokeWidth: 1.6
                strokeStyle: ShapePath.DashLine
                dashPattern: [2, 2.5]
                fillColor: "transparent"
                startX: root.xOf(last.at)
                startY: root.yOf(last.cents)

                PathLine {
                    x: root.xOf(100)
                    y: root.yOf(root.points[root.points.length - 1]?.cents ?? 0)
                }
            }
        }

        PlainLabel {
            x: root.xOf(0)
            anchors.bottom: parent.bottom
            text: qsTr("picked")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        PlainLabel {
            anchors.right: parent.left
            anchors.rightMargin: -root.xOf(100)
            anchors.bottom: parent.bottom
            text: qsTr("the note ends")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }

        MouseArea {
            id: mouse

            property int index: -1
            property var from: null
            property real pressX: 0
            property real pressY: 0
            property bool adding: false
            property bool added: false
            property bool out: false

            anchors.fill: parent
            preventStealing: true
            hoverEnabled: true
            cursorShape: near(mouseX, mouseY) >= 0 ? Qt.PointingHandCursor : Qt.CrossCursor

            function near(x: real, y: real): int {
                let best = -1;
                let least = 13 * root.unit;
                root.points.forEach((point, i) => {
                    const far = Math.hypot(root.xOf(point.at) - x, root.yOf(point.cents) - y);
                    if (far < least) {
                        least = far;
                        best = i;
                    }
                });
                return best;
            }

            onPressed: event => {
                pressX = event.x;
                pressY = event.y;
                out = false;
                from = root.copy();
                index = near(event.x, event.y);
                adding = index < 0;
                if (!adding) {
                    handles.itemAt(index).forceActiveFocus(Qt.MouseFocusReason);
                    return;
                }
                if (from.length >= root.mostPoints) {
                    root.panel.said(qsTr("There are eight points already."));
                    from = null;
                    return;
                }
                const at = Math.max(root.apart, Math.min(100, Math.round((event.x / root.unit - root.leftEdge)
                                                                         / (root.rightEdge - root.leftEdge) * 100)));
                index = from.findIndex(point => point.at >= at);
                if (index < 0)
                    index = from.length;
                if ((from[index] && from[index].at - at < root.apart)
                        || (from[index - 1] && at - from[index - 1].at < root.apart)) {
                    from = null;
                    return;
                }
                from.splice(index, 0, {
                    at: at,
                    cents: 0
                });
                pull(event.x, event.y);
            }
            function pull(x: real, y: real) {
                const curve = from.map(point => ({
                            at: point.at,
                            cents: point.cents
                        }));
                out = index > 0 && curve.length > 2 && root.isOut(x, y);
                if (out)
                    curve.splice(index, 1);
                else
                    root.moved(curve, index, x, y);
                root.drawn = root.lifted(curve, index);
            }
            onPositionChanged: event => {
                if (!pressed || !from)
                    return;
                if (!root.drawn && Math.hypot(event.x - pressX, event.y - pressY) < 3)
                    return;
                pull(event.x, event.y);
            }
            onReleased: {
                const curve = root.drawn;
                const at = index;
                const kept = !out;
                added = adding;
                from = null;
                if (!curve)
                    return;
                root.write(curve);
                if (kept)
                    handles.itemAt(at)?.forceActiveFocus(Qt.MouseFocusReason);
            }
            // Not the point its first click has just added. Handled here: a
            // handler of the point's own lets the list take a drag over.
            onDoubleClicked: event => {
                const at = near(event.x, event.y);
                if (!added && at >= 0)
                    root.drop(at);
            }
            onCanceled: letGo()
            /// The drag is given up: nothing is written.
            function letGo() {
                from = null;
                root.drawn = null;
            }

            HeldDrag {
                held: root.held
                history: root.panel.document
                onEscaped: mouse.letGo()
                onStepping: mouse.letGo()
            }
        }

        Repeater {
            id: handles

            // By number: the handles stay while the curve is drawn again.
            model: root.points.length

            Rectangle {
                required property int index
                readonly property var at: root.points[index] ?? ({
                        at: 0,
                        cents: 0
                    })

                objectName: "curvePoint-" + index
                x: root.xOf(at.at) - width / 2
                y: root.yOf(at.cents) - height / 2
                width: 13 * root.unit
                height: width
                radius: width / 2
                color: activeFocus ? Theme.accentInk : Theme.surface
                border.width: 2.2
                border.color: Theme.accentInk
                activeFocusOnTab: true
                Accessible.role: Accessible.Slider
                Accessible.focusable: true
                Accessible.name: qsTr("Point %1 of %2").arg(index + 1).arg(root.points.length)
                Accessible.description: qsTr("%1, at %2 % of the note")
                    .arg(at.cents === 0 ? "0" : root.symbol.amountText(at.cents)).arg(at.at)

                Keys.onPressed: event => {
                    let along = 0;
                    let far = 0;
                    switch (event.key) {
                    case Qt.Key_Left:
                        along = -5;
                        break;
                    case Qt.Key_Right:
                        along = 5;
                        break;
                    case Qt.Key_Up:
                        far = root.down ? -50 : 50;
                        break;
                    case Qt.Key_Down:
                        far = root.down ? 50 : -50;
                        break;
                    case Qt.Key_Delete:
                    case Qt.Key_Backspace:
                        event.accepted = true;
                        root.drop(index);
                        return;
                    default:
                        return;
                    }
                    event.accepted = true;
                    const curve = root.copy();
                    const point = curve[index];
                    if (index > 0)
                        point.at = Math.max(curve[index - 1].at + root.apart,
                                            Math.min(curve[index + 1] ? curve[index + 1].at - root.apart : 100,
                                                     point.at + along));
                    point.cents = Math.max(0, Math.min(root.most, point.cents + far));
                    if (curve.some(other => other.cents > 0))
                        root.write(curve);
                }
            }
        }
    }

    PaletteListen {
        objectName: "hearCurve"
        width: parent.width
        listens: root.active && root.panel.sound !== null && root.panel.canHear(root.symbol.id)
        tip: qsTranslate("EffectsPalette", "Listen")
        saysName: "curveSays"
        text: root.says
        onClicked: root.panel.hear(root.symbol.id, root.symbol.form)
    }
    PlainLabel {
        width: parent.width
        text: qsTr("A click in the empty part adds a point; out of the drawing it is gone.")
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
        color: Theme.inkSoft
    }
}
