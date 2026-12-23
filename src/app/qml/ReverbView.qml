// SPDX-License-Identifier: AGPL-3.0-or-later
// A reverb's own view (ADR-0446): the seconds its tail takes to fall 60 dB at
// each frequency, the frequency across and the seconds up, both on a log axis,
// with a handle on the curve for each value it depends on (the decay, the
// lows' and the highs' share of it, and the two frequencies where they meet
// the middle); and beside it the tail itself, the level against time for the
// lows, the middle and the highs, beginning after the pre-delay. The curve is
// the processor's own design, worked out again only when a value changes.
// The handles are dragged as the knobs are (heard at once, one undo step when
// let go, Escape gives back); from the keyboard Tab reaches each and the
// arrows and the wheel move it.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The track's hue, or the accent on a bus.
    property color tint: Theme.accent
    /// The drawing alone, for a small place: no numbers round it, no legend.
    property bool compact: false
    /// The parameter whose handle the host lights, -1 for none.
    property int litHandle: -1
    /// The parameter of the handle under the pointer or held, -1 for none.
    readonly property int touchedPlace: pointed
    property int pointed: -1
    /// Not used: a reverb's view has no live level, but every view takes the
    /// window's meters and the chain's point alike.
    property MeterHub meters: null
    property string chainPoint

    readonly property int levelRoom: compact ? 0 : 34
    readonly property int headRoom: compact ? 0 : 24
    readonly property int footRoom: 18
    /// Compact: the seconds under the drawing, where it is tall enough.
    readonly property int stripRoom: compact && height > 90 ? 16 : 0
    readonly property real plotHeight: Math.max(0, compact ? height - stripRoom
                                                          : height - headRoom - footRoom - 18)
    readonly property var handleNames: [qsTr("Decay"), qsTr("Low decay"), qsTr("High decay"),
                                        qsTr("Low crossover"), qsTr("High crossover")]
    readonly property var handleLetters: [qsTr("D", "decay handle"), qsTr("L", "low decay handle"),
                                          qsTr("H", "high decay handle"), "", ""]
    readonly property color lineColour: root.editor.openBypassed ? Theme.faint : root.tint

    function seconds(value) {
        return value >= 10 ? value.toLocaleString(Qt.locale(), "f", 0) : value >= 1 ? value.toLocaleString(Qt.locale(), "f", 1) : value.toLocaleString(Qt.locale(), "f", 2);
    }
    function timeText(value) {
        return value < 1 ? Math.round(value * 1000) + " ms" : root.seconds(value) + " s";
    }
    function hertzText(value) {
        return value >= 1000 ? (value / 1000) + "k" : String(value);
    }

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
    Accessible.name: qsTr("Reverb")

    ReverbEditor {
        id: rev

        objectName: "reverbEditor"
        editor: root.editor
    }
    HeldDrag {
        held: rev.held
        onEscaped: rev.cancel()
    }

    // ---- The decay by frequency ---------------------------------------------------------
    Text {
        objectName: "reverbDecayCaption"
        visible: !root.compact
        x: decayDisplay.x
        y: 2
        height: root.headRoom - 4
        width: decayDisplay.width
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        text: qsTr("Seconds to fall 60 dB, by frequency")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    Repeater {
        model: root.compact ? [] : [0.1, 1, 10]

        delegate: Text {
            required property var modelData

            x: decayDisplay.x - width - 4
            y: decayDisplay.y + rev.yOfSeconds(modelData) * decayDisplay.height - height / 2
            horizontalAlignment: Text.AlignRight
            text: modelData + " s"
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Repeater {
        model: root.compact ? [] : [100, 1000, 10000]

        delegate: Text {
            required property var modelData

            x: decayDisplay.x + rev.xOfHz(modelData) * decayDisplay.width - width / 2
            y: decayDisplay.y + decayDisplay.height + 1
            text: root.hertzText(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Rectangle {
        visible: !root.compact
        x: decayDisplay.x
        y: decayDisplay.y
        width: decayDisplay.width
        height: decayDisplay.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    ReverbDecay {
        id: decayDisplay

        objectName: "reverbDecay"
        x: root.levelRoom
        y: root.headRoom
        height: Math.max(0, root.plotHeight)
        width: Math.max(0, root.compact ? root.width : root.width * 0.5 - root.levelRoom - 8)
        editor: rev
        grid: Theme.line
        curve: root.lineColour
        crossover: Qt.alpha(Theme.inkSoft, 0.6)
        thickness: 1.75
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Reverb decay by frequency")
        Accessible.description: qsTr("Frequency across, seconds to fall 60 dB up")

        Repeater {
            model: 5

            delegate: Rectangle {
                id: grab

                required property int index
                readonly property bool crossing: index >= 3
                readonly property string valueText: {
                    // Compiled, a value a binding only reads is no dependency of it: each
                    // binding here uses the one it runs again for.
                    if (rev.version < 0)
                        return "";
                    return rev.textOf(index);
                }
                readonly property real shareX: {
                    if (rev.version < 0)
                        return 0;
                    return rev.xOf(index);
                }
                readonly property real shareY: {
                    if (rev.version < 0)
                        return 0;
                    return rev.yOf(index);
                }

                readonly property int place: rev.parameterOf(index)
                opacity: enabled ? 1 : 0
                readonly property bool lit: root.litHandle === place
                readonly property bool touched: area.pressed || area.containsMouse
                onTouchedChanged: root.point(place, touched)

                objectName: "reverbHandle" + index
                visible: rev.active
                enabled: rev.active
                x: root.compact ? root.within(shareX * decayDisplay.width - width / 2, 0,
                                              decayDisplay.width - width)
                                : shareX * decayDisplay.width - width / 2
                y: {
                    // The full view lets half of it past an edge.
                    const past = root.compact ? 0 : height / 2;
                    return root.within(shareY * decayDisplay.height - height / 2, -past,
                                       decayDisplay.height - height + past);
                }
                width: 16
                height: 16
                radius: crossing ? 3 : 8
                z: 2
                color: lit ? Theme.ink : area.pressed ? root.tint : Theme.surface
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : lit ? Theme.ink : root.tint
                activeFocusOnTab: rev.active
                Accessible.role: Accessible.Slider
                Accessible.name: qsTr("%1, %2").arg(root.handleNames[index]).arg(valueText)
                Accessible.description: crossing
                    ? qsTr("Drag it along the curve, or use the arrows or the wheel: right raises it")
                    : qsTr("Drag it up or down, or use the arrows or the wheel: up raises it")

                Text {
                    anchors.centerIn: parent
                    text: root.handleLetters[grab.index]
                    textFormat: Text.PlainText
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    color: grab.lit ? Theme.surface : area.pressed ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its value beside it while it is held or pointed at.
                Rectangle {
                    visible: area.pressed || area.containsMouse || grab.activeFocus
                    x: {
                        const side = grab.x + grab.width + width + 4 > decayDisplay.width
                                     ? -width - 4 : grab.width + 4;
                        return root.compact
                               ? root.within(side, -grab.x, decayDisplay.width - grab.x - width) : side;
                    }
                    y: {
                        const side = grab.y < height ? grab.height : -height;
                        return root.compact
                               ? root.within(side, -grab.y, decayDisplay.height - grab.y - height) : side;
                    }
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
                        text: qsTr("%1 %2").arg(root.handleNames[grab.index]).arg(grab.valueText)
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.ink
                    }
                }

                MouseArea {
                    id: area

                    property real start

                    anchors.fill: parent
                    anchors.margins: -4
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: grab.crossing ? Qt.SizeHorCursor : Qt.SizeVerCursor
                    onPressed: mouse => {
                        grab.forceActiveFocus();
                        rev.grab(grab.index);
                        const at = mapToItem(decayDisplay, mouse.x, mouse.y);
                        start = grab.crossing ? at.x : at.y;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = mapToItem(decayDisplay, mouse.x, mouse.y);
                        rev.move(grab.crossing ? (at.x - start) / decayDisplay.width
                                               : (at.y - start) / decayDisplay.height);
                    }
                    onReleased: rev.release()
                    onCanceled: rev.cancel()
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        rev.nudge(grab.index, event.angleDelta.y / 120,
                                  (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                        event.accepted = true;
                    }
                }

                Keys.onPressed: event => {
                    const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                    switch (event.key) {
                    case Qt.Key_Left:
                    case Qt.Key_Down:
                        rev.nudge(grab.index, -1, fine);
                        break;
                    case Qt.Key_Right:
                    case Qt.Key_Up:
                        rev.nudge(grab.index, 1, fine);
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }
    }

    // ---- The tail ----------------------------------------------------------------------------
    Text {
        objectName: "reverbTailCaption"
        visible: !root.compact
        x: tailDisplay.x
        y: 2
        height: root.headRoom - 4
        width: tailDisplay.width
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        text: qsTr("The tail: level against time")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    Repeater {
        model: root.compact ? [] : [0, -20, -40, -60]

        delegate: Text {
            required property var modelData

            x: tailDisplay.x - width - 4
            y: tailDisplay.y + rev.tailY(modelData) * tailDisplay.height - height / 2
            horizontalAlignment: Text.AlignRight
            text: String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Repeater {
        model: root.compact ? 0 : 6

        delegate: Text {
            required property int index

            readonly property real at: {
                if (rev.version < 0)
                    return 0;
                return rev.tailSpan * index / 5;
            }

            x: tailDisplay.x + tailDisplay.width * index / 5 - (index === 0 ? 0 : width / 2)
            y: tailDisplay.y + tailDisplay.height + 1
            text: index === 0 ? "0" : root.seconds(at) + (index === 5 ? " s" : "")
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Rectangle {
        visible: !root.compact
        x: tailDisplay.x
        y: tailDisplay.y
        width: tailDisplay.width
        height: tailDisplay.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    ReverbTail {
        id: tailDisplay

        objectName: "reverbTail"
        visible: !root.compact
        x: decayDisplay.x + decayDisplay.width + 52
        y: root.headRoom
        width: Math.max(0, root.width - x - 14)
        height: Math.max(0, root.plotHeight)
        editor: rev
        grid: Theme.line
        line: root.lineColour
        gap: Qt.alpha(Theme.ink, 0.07)
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Reverb tail")
        Accessible.description: {
            if (rev.version < 0)
                return "";
            return qsTr("Pre-delay %1, then the lows fall 60 dB in %2, the middle in %3 and the highs in %4")
                .arg(root.timeText(rev.preDelay)).arg(root.timeText(rev.bandSeconds(0)))
                .arg(root.timeText(rev.bandSeconds(1))).arg(root.timeText(rev.bandSeconds(2)));
        }
    }

    // What the three lines of the tail are, and the values in words.
    Row {
        id: legend

        objectName: "reverbLegend"
        visible: !root.compact
        // Under the tail; in a narrow view it starts further left, so that it
        // ends inside it.
        x: Math.min(tailDisplay.x, Math.max(0, root.width - width - 8))
        y: tailDisplay.y + tailDisplay.height + 14
        spacing: 10

        Repeater {
            model: root.compact ? [] : [{ "name": qsTr("Lows"), "hz": "100", "thick": 1.25, "opacity": 0.6 },
                    { "name": qsTr("Mids"), "hz": "1k", "thick": 2.25, "opacity": 1.0 },
                    { "name": qsTr("Highs"), "hz": "8k", "thick": 1.25, "opacity": 0.6 }]

            delegate: Row {
                id: entry

                required property int index
                required property var modelData

                spacing: 4

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12
                    height: entry.modelData.thick
                    color: root.lineColour
                    opacity: entry.modelData.opacity
                }
                Text {
                    text: {
                        if (rev.version < 0)
                            return "";
                        return qsTr("%1 (%2) %3").arg(entry.modelData.name).arg(entry.modelData.hz)
                            .arg(root.timeText(rev.bandSeconds(entry.index)));
                    }
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
            }
        }
    }

    Text {
        objectName: "reverbCaption"
        visible: !root.compact || root.stripRoom > 0
        x: decayDisplay.x
        y: decayDisplay.y + decayDisplay.height + (root.compact ? 1 : 14)
        width: Math.max(0, root.compact ? root.width : legend.x - x - 8)
        horizontalAlignment: root.compact ? Text.AlignHCenter : Text.AlignLeft
        elide: Text.ElideRight
        text: {
            if (rev.version < 0)
                return "";
            // Compact: the lows', the middle's and the highs' seconds alone.
            if (root.compact)
                return [0, 1, 2].map(band => root.timeText(rev.bandSeconds(band))).join("   ");
            return rev.preDelaySynced ? qsTr("Pre-delay %1, following the tempo").arg(root.timeText(rev.preDelay))
                                      : qsTr("Pre-delay %1").arg(root.timeText(rev.preDelay));
        }
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
}
