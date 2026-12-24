// SPDX-License-Identifier: AGPL-3.0-or-later
// A limiter's own view (ADR-0449): the level coming out and the gain reduction
// scrolling past, the ceiling as a line across them that is dragged up and
// down (heard at once, one undo step when let go), and beside them the
// loudness and the true peak against that ceiling as numbers. From the
// keyboard the handle takes Tab, the arrows and the wheel move it, Escape gives
// a drag back.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The window's meters; none, nothing scrolls.
    property MeterHub meters: null
    /// The point after the chain, as the meters name it ("track:2").
    property string chainPoint
    property color tint: Theme.accent
    /// The drawing alone, for a small place: no numbers round it, no legend.
    property bool compact: false
    /// The parameter whose handle the host lights, -1 for none.
    property int litHandle: -1
    /// The parameter of the handle under the pointer or held, -1 for none.
    readonly property int touchedPlace: pointed
    property int pointed: -1

    readonly property int levelRoom: compact ? 0 : 28
    /// Under the history: the legend and the caption, whichever takes more lines.
    readonly property int captionRoom: Math.max(18, 4 + Math.ceil(Math.max(legend.height, caption.height)))
    readonly property real plotHeight: compact ? height
                                               : Math.max(0, height - 4 - captionRoom - 8)
    /// The point inside the chain (or the rig) at the open limiter.
    function pointAt(side) {
        return root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, side) : "";
    }
    readonly property string reductionPoint: root.editor.openId > 0
        ? root.editor.reductionPoint(root.chainPoint) : ""
    /// A loudness or a peak as written, "-" for nothing yet.
    function written(value, unit) {
        return isFinite(value) ? value.toLocaleString(Qt.locale(), "f", 1) + " " + unit : "-";
    }
    readonly property bool overCeiling: isFinite(numbers.truePeak) && lim.active
        && numbers.truePeak > lim.ceiling + 0.05

    function point(place, on) {
        if (on)
            root.pointed = place;
        else if (root.pointed === place)
            root.pointed = -1;
    }
    function within(value, low, high) {
        return Math.max(low, Math.min(high, value));
    }

    implicitHeight: 200
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Limiter")

    LimiterEditor {
        id: lim

        objectName: "limiterEditor"
        editor: root.editor
    }
    HeldDrag {
        held: lim.held >= 0
        onEscaped: lim.cancel(lim.held)
    }

    // ---- The levels scrolling past ----------------------------------------------
    Repeater {
        model: root.compact ? [] : [0, -12, -24, -36, -48]

        delegate: Text {
            required property var modelData

            x: 0
            width: root.levelRoom - 6
            y: history.y + (1 - lim.levelShare(modelData)) * history.height
               - height / 2
            horizontalAlignment: Text.AlignRight
            text: String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Rectangle {
        visible: !root.compact
        x: history.x
        y: history.y
        width: history.width
        height: history.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    // The points inside the chain, kept asked for while it shows.
    MeterAsk {
        hub: root.meters
        point: root.pointAt("before")
        active: root.meters !== null && lim.active
    }
    MeterAsk {
        hub: root.meters
        point: root.pointAt("after")
        active: root.meters !== null && lim.active
    }

    CompressorHistory {
        id: history

        objectName: "limiterHistory"
        x: root.levelRoom
        y: root.compact ? 0 : 4
        width: Math.max(0, root.compact ? root.width : root.width * 0.64 - root.levelRoom)
        height: root.plotHeight
        hub: root.meters
        point: root.reductionPoint
        before: root.pointAt("before")
        after: root.pointAt("after")
        effectId: root.editor.openId
        active: root.meters !== null && lim.active
        threshold: lim.ceiling
        grid: Theme.line
        input: Qt.alpha(Theme.inkSoft, 0.16)
        output: Qt.alpha(root.tint, 0.26)
        outputLine: root.editor.openBypassed ? Theme.faint : root.tint
        reduction: Qt.alpha(Theme.warning, 0.5)
        mark: root.editor.openBypassed ? Theme.faint : Theme.ink
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Level out and gain reduction")
        Accessible.description: qsTr("The last eight seconds, with the ceiling as a line")
    }

    // Compact: the reduction now, while there is some.
    Text {
        visible: root.compact && history.reductionNow > 0.1
        x: 6
        y: 4
        text: qsTr("−%1 dB").arg(history.reductionNow.toLocaleString(Qt.locale(), "f", 1))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSmall
        color: Theme.solo
        Accessible.ignored: true
    }

    // The ceiling's handle, on its line at the right end of the history.
    Rectangle {
        id: handle

        objectName: "limiterCeiling"
        readonly property int place: 1
        opacity: enabled ? 1 : 0
        readonly property bool lit: root.litHandle === place
        readonly property bool touched: grip.pressed || grip.containsMouse
        onTouchedChanged: root.point(place, touched)
        readonly property string valueText: root.editor.formatValue(1, lim.ceiling)

        visible: lim.active
        enabled: lim.active
        x: history.x + history.width - width - 4
        y: root.compact
           ? root.within(lim.ceilingY * history.height - height / 2, 0, history.height - height)
           : history.y + lim.ceilingY * history.height - height / 2
        width: 40
        height: 16
        radius: 8
        z: 2
        color: lit ? Theme.ink : grip.pressed ? root.tint : Theme.surface
        border.width: activeFocus ? 2 : 1.5
        border.color: activeFocus ? Theme.accentInk : lit ? Theme.ink : root.tint
        activeFocusOnTab: lim.active
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Ceiling, %1").arg(valueText)
        Accessible.description: qsTr("Drag it up or down, or use the arrows or the wheel")

        Text {
            anchors.centerIn: parent
            text: handle.valueText
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: handle.lit ? Theme.surface : grip.pressed ? Theme.accentText : Theme.ink
            Accessible.ignored: true
        }

        MouseArea {
            id: grip

            property real offset

            anchors.fill: parent
            anchors.margins: -4
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SizeVerCursor
            onPressed: mouse => {
                handle.forceActiveFocus();
                lim.grab(LimiterEditor.Ceiling);
                const at = mapToItem(history, mouse.x, mouse.y);
                offset = lim.ceilingY * history.height - at.y;
            }
            onPositionChanged: mouse => {
                if (!pressed)
                    return;
                const at = mapToItem(history, mouse.x, mouse.y);
                lim.move(LimiterEditor.Ceiling, 0, (at.y + offset) / history.height);
            }
            onReleased: lim.release(LimiterEditor.Ceiling)
            onCanceled: lim.cancel(LimiterEditor.Ceiling)
        }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                lim.nudge(LimiterEditor.Ceiling, event.angleDelta.y / 120,
                          (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                event.accepted = true;
            }
        }

        Keys.onPressed: event => {
            const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
            switch (event.key) {
            case Qt.Key_Left:
            case Qt.Key_Down:
                lim.nudge(LimiterEditor.Ceiling, -1, fine);
                break;
            case Qt.Key_Right:
            case Qt.Key_Up:
                lim.nudge(LimiterEditor.Ceiling, 1, fine);
                break;
            default:
                return;
            }
            event.accepted = true;
        }
    }

    // The legend under the history, on as many lines as it takes there.
    PlotLegend {
        id: legend

        visible: !root.compact
        x: history.x
        y: history.y + history.height + 4
        width: history.width
        entries: [{ "name": qsTr("Before"), "colour": Qt.alpha(Theme.inkSoft, 0.5) },
                  { "name": qsTr("Out"), "colour": root.tint },
                  { "name": qsTr("Reduction"), "colour": Theme.warning },
                  { "name": qsTr("Ceiling"), "colour": Theme.ink }]
    }

    // ---- The numbers ------------------------------------------------------------------
    MeterNumbers {
        id: numbers

        objectName: "limiterNumbers"
        hub: root.meters
        point: root.pointAt("after")
        active: root.meters !== null && lim.active && !root.compact
    }

    Column {
        id: readouts

        objectName: "limiterReadouts"
        visible: !root.compact
        x: history.x + history.width + 18
        y: 4
        width: Math.max(0, root.width - x - 12)
        spacing: stacked ? 4 : 6
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("Loudness and peaks out")

        /// Each value goes under its name where the longest does not leave room
        /// for one beside it. The ceiling is left to its handle there.
        readonly property bool stacked: names.some(name =>
            letters.advanceWidth(name) + 8 + letters.advanceWidth(root.written(-88.8, qsTr("LUFS"))) > width)
        readonly property var names: [qsTr("Momentary"), qsTr("Integrated"), qsTr("True peak"),
            qsTr("Ceiling"), qsTr("Reduction")]
        readonly property var values: [root.written(numbers.momentary, qsTr("LUFS")),
            root.written(numbers.integrated, qsTr("LUFS")),
            root.written(numbers.truePeak, qsTr("dBTP")),
            root.editor.formatValue(1, lim.ceiling),
            qsTr("%1 dB").arg((-history.reductionNow).toLocaleString(Qt.locale(), "f", 1))]

        FontMetrics {
            id: letters

            font.pixelSize: Theme.fontCaption
        }

        Repeater {
            model: root.compact ? 0 : readouts.names.length

            delegate: Item {
                id: line

                required property int index
                readonly property string name: readouts.names[index]
                readonly property string value: readouts.values[index]
                readonly property bool warns: index === 2 && root.overCeiling

                width: readouts.width
                height: reading.y + reading.height
                visible: !readouts.stacked || index !== 3

                Text {
                    id: label

                    width: Math.min(implicitWidth, line.width)
                    text: line.name
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                Text {
                    id: reading

                    y: readouts.stacked ? label.height : 0
                    width: line.width
                    horizontalAlignment: readouts.stacked ? Text.AlignLeft : Text.AlignRight
                    text: line.value
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    font.weight: line.warns ? Font.DemiBold : Font.Normal
                    color: line.warns ? Theme.warning : Theme.ink
                    Accessible.name: qsTr("%1, %2").arg(line.name).arg(line.value)
                }
            }
        }
    }

    // Whether what comes out holds under the ceiling, in words.
    Text {
        id: caption

        objectName: "limiterCaption"
        visible: !root.compact
        x: readouts.x
        y: history.y + history.height + 4
        width: readouts.width
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        elide: Text.ElideRight
        text: !isFinite(numbers.truePeak) ? qsTr("Play to read the peaks")
              : root.overCeiling ? qsTr("The true peak is over the ceiling")
              : qsTr("Held under the ceiling")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: root.overCeiling ? Theme.warning : Theme.inkSoft
        Accessible.ignored: true
    }
}
