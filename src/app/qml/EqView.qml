// SPDX-License-Identifier: AGPL-3.0-or-later
// An equaliser's own view (ADR-0424): its response as a curve over the
// spectrum before it and after it, a piano along the frequency axis, and a
// node a band. A node is dragged for its frequency and gain, the wheel over
// it sets its width (Q), a press on empty room adds a band there; held with
// Alt, or with the right button, its band is heard alone. Each gesture is one
// undo step. From the keyboard, Tab goes from node to node, the arrows move
// one, + and - set its width, Enter types its frequency ("2k", "A4") and
// Delete takes it out.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The window's meters; none, no spectrum shows.
    property MeterHub meters: null
    /// The point after the chain, as the meters name it ("track:2").
    property string chainPoint
    property color tint: Theme.accent
    /// Whether the spectra show; the hub works one out only while they do.
    property bool spectra: true
    /// The drawing alone, for a small place: no numbers round it, no legend.
    property bool compact: false
    /// The parameter whose handle the host lights, -1 for none.
    property int litHandle: -1
    /// The parameter of the handle under the pointer or held, -1 for none.
    readonly property int touchedPlace: pointed
    property int pointed: -1

    readonly property int gainRoom: compact ? 0 : 30
    /// Compact, the room is for the words lows, mids and highs, where it is tall
    /// enough to spare it.
    readonly property int frequencyRoom: !compact ? 16 : height > 90 && enabled ? 17 : 0
    readonly property int pianoHeight: compact ? 0 : 12
    /// The point inside the chain at the open equaliser: "<chain>:before:<id>".
    function pointAt(side) {
        return root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, side) : "";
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

    implicitHeight: 220
    /// Its bands, for what chooses one outside the drawing.
    readonly property alias bands: eq
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Equaliser")

    EqEditor {
        id: eq

        objectName: "eqEditor"
        editor: root.editor
    }

    // The gains along the left edge.
    Repeater {
        model: {
            // Compiled, a value a binding only reads is no dependency of it: each
            // binding here uses the one it runs again for.
            return !root.compact && eq.range > 0 ? eq.gridGains() : [];
        }

        delegate: Text {
            required property var modelData

            x: 0
            width: root.gainRoom - 6
            y: eq.range > 0 ? plot.y + eq.yOf(modelData) * plot.height - height / 2 : 0
            horizontalAlignment: Text.AlignRight
            text: modelData > 0 ? "+" + modelData : String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    // The frequencies under the piano.
    AxisMarks {
        visible: !root.compact
        x: plot.x
        y: piano.y + piano.height + 1
        width: plot.width
        marks: [50, 100, 200, 500, 1000, 2000, 5000, 10000].map(
                   hz => ({ "share": eq.xOf(hz), "text": eq.frequencyText(hz) }))
    }

    Rectangle {
        id: well

        visible: !root.compact
        x: plot.x
        y: plot.y
        width: plot.width
        height: plot.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    Item {
        id: plot

        objectName: "eqPlot"
        x: root.gainRoom
        y: root.compact ? 0 : 4
        width: Math.max(0, root.width - x - (root.compact ? 0 : 8))
        height: Math.max(0, root.height - y - root.pianoHeight - root.frequencyRoom
                            - (root.compact ? 0 : 2))
        clip: true
        // From the keyboard, Enter adds a bell at 1 kHz, as a press on the
        // curve adds one where it falls.
        activeFocusOnTab: true
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Equaliser curve")
        Accessible.description: qsTr("Enter adds a band")
        Keys.onPressed: event => {
            if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter
                    && event.key !== Qt.Key_Insert)
                return;
            const band = eq.press(eq.xOf(1000), eq.yOf(0));
            if (band >= 0)
                eq.release(band);
            event.accepted = true;
        }

        // The keyboard's focus on the curve.
        Rectangle {
            anchors.fill: parent
            visible: plot.activeFocus
            color: "transparent"
            radius: Theme.radiusSmall
            border.width: 2
            border.color: Theme.accentInk
            z: 5
            Accessible.ignored: true
        }

        EqSpectrum {
            objectName: "eqSpectrumBefore"
            anchors.fill: parent
            hub: root.meters
            point: root.pointAt("before")
            active: root.spectra && root.meters !== null
            colour: Qt.alpha(Theme.inkSoft, 0.16)
        }
        EqSpectrum {
            objectName: "eqSpectrumAfter"
            anchors.fill: parent
            hub: root.meters
            point: root.pointAt("after")
            active: root.spectra && root.meters !== null
            colour: Qt.alpha(root.tint, 0.26)
        }
        EqDisplay {
            id: display

            objectName: "eqDisplay"
            anchors.fill: parent
            editor: eq
            grid: Theme.line
            curve: root.editor.openBypassed ? Theme.faint : root.tint
            area: Qt.alpha(root.tint, 0.1)
            band: Qt.alpha(root.tint, 0.2)
            ghost: Qt.alpha(root.tint, 0.45)
            thickness: 1.75
        }

        // The room around the nodes: a press adds a band there.
        MouseArea {
            id: room

            /// The band being added, -1 for none.
            property int adding: -1

            objectName: "eqRoom"
            anchors.fill: parent
            hoverEnabled: true
            enabled: eq.active
            cursorShape: eq.room ? Qt.CrossCursor : Qt.ArrowCursor
            onPressed: mouse => {
                room.adding = eq.press(mouse.x / width, mouse.y / height);
                if (room.adding < 0)
                    mouse.accepted = false;
            }
            onPositionChanged: mouse => {
                if (room.adding >= 0)
                    eq.move(room.adding, mouse.x / width, mouse.y / height);
                else
                    eq.hover(mouse.x / width, mouse.y / height, true);
            }
            onReleased: {
                eq.release(room.adding);
                room.adding = -1;
            }
            onCanceled: {
                eq.cancel(room.adding);
                room.adding = -1;
            }
            onExited: eq.hover(0, 0, false)
            HeldDrag {
                held: room.adding >= 0
                onEscaped: {
                    eq.cancel(room.adding);
                    room.adding = -1;
                }
            }
        }

        // Where a press would add a band.
        Rectangle {
            objectName: "eqGhost"
            visible: eq.ghost.x !== undefined
            x: (eq.ghost.x ?? 0) * plot.width - width / 2
            y: (eq.ghost.y ?? 0) * plot.height - height / 2
            width: 12
            height: 12
            radius: 6
            color: "transparent"
            border.width: 1.5
            border.color: Qt.alpha(root.tint, 0.6)
            Accessible.ignored: true
        }

        Repeater {
            model: eq

            delegate: Rectangle {
                id: node

                required property int index
                required property int band
                required property string shape
                required property real frequency
                required property real gain
                required property real q
                required property bool bypassed
                required property real nodeX
                required property real nodeY
                required property string text
                required property bool shaped

                readonly property bool chosen: eq.selected === band
                readonly property bool held: grip.pressed
                /// Its frequency being typed.
                property bool typing: false
                /// Its frequency's place among the effect's parameters: after the
                /// output, six values a band.
                readonly property int place: 2 + band * 6
                /// Any of its band's values lights it.
                readonly property bool lit: root.litHandle >= 1
                                            && Math.floor((root.litHandle - 1) / 6) === band
                readonly property bool touched: grip.pressed || grip.containsMouse
                onTouchedChanged: root.point(place, touched)
                Component.onDestruction: root.point(place, false)

                /// Takes its band out; the keyboard stays, on the curve.
                function remove() {
                    if (activeFocus)
                        plot.forceActiveFocus();
                    eq.remove(band);
                }

                objectName: "eqNode"
                x: root.compact ? root.within(nodeX * plot.width - width / 2, 0, plot.width - width)
                                : nodeX * plot.width - width / 2
                y: root.compact ? root.within(nodeY * plot.height - height / 2, 0, plot.height - height)
                                : nodeY * plot.height - height / 2
                width: 16
                height: 16
                radius: 8
                z: chosen ? 2 : 1
                color: lit ? Theme.ink : chosen ? root.tint : Theme.surface
                opacity: !enabled ? 0 : bypassed ? 0.5 : 1
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : lit ? Theme.ink : root.tint
                activeFocusOnTab: true
                Accessible.role: Accessible.Slider
                Accessible.name: node.text
                Accessible.description: qsTr("Arrows move it, plus and minus set its width, Enter types its frequency, Delete removes it")
                onActiveFocusChanged: {
                    if (activeFocus)
                        eq.selected = node.band;
                }

                Text {
                    anchors.centerIn: parent
                    text: node.band + 1
                    textFormat: Text.PlainText
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    color: node.lit ? Theme.surface : node.chosen ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its values beside it while it is chosen.
                Rectangle {
                    visible: node.chosen && (node.held || grip.containsMouse || node.activeFocus)
                    x: {
                        const side = node.x + node.width + width + 4 > plot.width ? -width - 4
                                                                                   : node.width + 4;
                        return root.compact ? root.within(side, -node.x, plot.width - node.x - width)
                                            : side;
                    }
                    y: {
                        const side = node.y < height ? node.height : -height;
                        return root.compact ? root.within(side, -node.y, plot.height - node.y - height)
                                            : side;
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
                        text: {
                            let words = eq.frequencyText(node.frequency) + " Hz  "
                                        + eq.noteText(node.frequency);
                            if (node.shaped)
                                words += "  " + (node.gain > 0 ? "+" : "") + node.gain.toLocaleString(Qt.locale(), "f", 1) + " dB";
                            if (node.shape !== "low-shelf" && node.shape !== "high-shelf")
                                words += "  Q " + node.q.toLocaleString(Qt.locale(), "f", 2);
                            return words;
                        }
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.ink
                    }
                }

                // Its frequency typed: "250", "2k", "A4"; Enter puts it in
                // the song, Escape gives it up.
                Loader {
                    active: node.typing
                    visible: active
                    x: {
                        const side = node.x + node.width + 124 > plot.width ? -124 : node.width + 4;
                        return root.compact ? root.within(side, -node.x, plot.width - node.x - 120)
                                            : side;
                    }
                    y: node.y < 34 ? node.height : -34
                    z: 3
                    sourceComponent: Field {
                        objectName: "eqFrequencyField"
                        implicitWidth: 120
                        text: eq.frequencyText(node.frequency)
                        placeholderText: qsTr("2k or A4")
                        Accessible.name: qsTr("Frequency of band %1").arg(node.band + 1)
                        Component.onCompleted: {
                            selectAll();
                            forceActiveFocus();
                        }
                        onAccepted: {
                            if (eq.typeFrequency(node.band, text)) {
                                node.typing = false;
                                node.forceActiveFocus();
                            }
                        }
                        onActiveFocusChanged: {
                            if (!activeFocus)
                                node.typing = false;
                        }
                        Keys.onEscapePressed: {
                            node.typing = false;
                            node.forceActiveFocus();
                        }
                    }
                }

                MouseArea {
                    id: grip

                    property point offset

                    anchors.fill: parent
                    anchors.margins: -4
                    hoverEnabled: true
                    preventStealing: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.SizeAllCursor
                    onPressed: mouse => {
                        node.forceActiveFocus();
                        const solo = mouse.button === Qt.RightButton
                                     || (mouse.modifiers & Qt.AltModifier);
                        eq.grab(node.band, solo);
                        const at = mapToItem(plot, mouse.x, mouse.y);
                        offset = Qt.point(node.nodeX * plot.width - at.x,
                                          node.nodeY * plot.height - at.y);
                    }
                    onPositionChanged: mouse => {
                        if (!pressed || pressedButtons & Qt.RightButton)
                            return;
                        const at = mapToItem(plot, mouse.x, mouse.y);
                        eq.move(node.band, (at.x + offset.x) / plot.width,
                                (at.y + offset.y) / plot.height);
                    }
                    onReleased: eq.release(node.band)
                    onCanceled: eq.cancel(node.band)
                    onDoubleClicked: mouse => {
                        if (mouse.button === Qt.LeftButton)
                            node.remove();
                    }
                }
                HeldDrag {
                    held: node.held
                    onEscaped: eq.cancel(node.band)
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        eq.turn(node.band, event.angleDelta.y / 120,
                                (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                        event.accepted = true;
                    }
                }

                Keys.onPressed: event => {
                    const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                    switch (event.key) {
                    case Qt.Key_Left:
                        eq.nudge(node.band, -1, 0, fine);
                        break;
                    case Qt.Key_Right:
                        eq.nudge(node.band, 1, 0, fine);
                        break;
                    case Qt.Key_Up:
                        eq.nudge(node.band, 0, 1, fine);
                        break;
                    case Qt.Key_Down:
                        eq.nudge(node.band, 0, -1, fine);
                        break;
                    case Qt.Key_Plus:
                    case Qt.Key_Equal:
                        eq.turn(node.band, 1, fine);
                        break;
                    case Qt.Key_Minus:
                        eq.turn(node.band, -1, fine);
                        break;
                    case Qt.Key_Delete:
                    case Qt.Key_Backspace:
                        node.remove();
                        break;
                    case Qt.Key_Return:
                    case Qt.Key_Enter:
                        node.typing = true;
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }
    }

    // Compact: what part of the sound is where, and the ticks between.
    Repeater {
        model: root.compact && root.height > 90 && root.enabled
               ? [{ "name": qsTr("lows"), "from": 20, "to": 250 },
                  { "name": qsTr("mids"), "from": 250, "to": 3000 },
                  { "name": qsTr("highs"), "from": 3000, "to": 20000 }] : []

        delegate: Item {
            id: part

            required property var modelData

            x: eq.xOf(modelData.from) * plot.width
            y: plot.height
            width: eq.xOf(modelData.to) * plot.width - x
            height: root.frequencyRoom

            Rectangle {
                visible: part.modelData.from > 20
                width: 1
                height: part.height
                color: Theme.line
                Accessible.ignored: true
            }
            Text {
                anchors.centerIn: parent
                text: part.modelData.name
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                Accessible.ignored: true
            }
        }
    }

    // A piano along the frequency axis.
    Rectangle {
        id: piano

        visible: !root.compact
        x: plot.x
        y: plot.y + plot.height + 2
        width: plot.width
        height: root.pianoHeight
        color: Theme.surface
        border.width: 1
        border.color: Theme.line
        Accessible.ignored: true

        EqPiano {
            anchors.fill: parent
            keys: Qt.alpha(Theme.ink, 0.6)
        }
    }

    // The gain the auto gain adds, while it is on.
    Text {
        objectName: "eqAutoGain"
        visible: eq.autoGainOn && !root.compact
        x: plot.x + plot.width - width - 6
        y: plot.y + 4
        text: qsTr("Auto gain %1 dB").arg((eq.autoGain > 0 ? "+" : "") + eq.autoGain.toLocaleString(Qt.locale(), "f", 1))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }
}
