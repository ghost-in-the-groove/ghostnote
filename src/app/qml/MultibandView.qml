// SPDX-License-Identifier: AGPL-3.0-or-later
// A multiband's own view (ADR-0450): the spectrum of the sound before and
// after it, split into its bands by the crossovers, which are vertical lines
// dragged across it. Each band is a column with its gain as a line and a
// handle on it, dragged up and down, and the gain reduction its compressor is
// taking off hanging from that line as it plays. A band is picked by a click
// in its column or by its chip, and its threshold, ratio and gain show as
// knobs beside the display, with the depth. A drag is heard at once and is one
// undo step when let go; from the keyboard Tab goes from handle to handle, the
// arrows and the wheel move one, Escape gives a drag back.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The window's meters; none, nothing shows.
    property MeterHub meters: null
    /// The point after the chain, as the meters name it ("track:2").
    property string chainPoint
    property color tint: Theme.accent

    readonly property int gainRoom: 30
    readonly property int frequencyRoom: 16
    readonly property int knobsRoom: 164
    /// The point inside the chain (or the rig) at the open multiband.
    function pointAt(side) {
        return root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, side) : "";
    }
    readonly property string reductionPoint: root.editor.openId > 0
        ? root.editor.reductionPoint(root.chainPoint) : ""
    readonly property color ink: root.editor.openBypassed ? Theme.faint : root.tint
    function bandName(band, bands) {
        if (band === 0)
            return qsTr("Low");
        return band === bands - 1 ? qsTr("High") : qsTr("Mid");
    }
    /// A frequency as a label on the axis: "500", "2k".
    function frequencyLabel(hz) {
        return hz >= 1000 ? (hz / 1000) + "k" : String(hz);
    }
    /// The parameter as the open effect's sections hold it, for a knob.
    function parameterAt(place) {
        for (const section of root.editor.openSections) {
            for (const parameter of section.parameters) {
                if (parameter.place === place)
                    return parameter;
            }
        }
        return undefined;
    }

    implicitHeight: 170
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Multiband dynamics")

    MultibandEditor {
        id: mb

        objectName: "multibandEditor"
        editor: root.editor
    }

    // The gains along the left edge.
    Repeater {
        model: {
            mb.bands;
            return mb.gridGains();
        }

        delegate: Text {
            required property var modelData

            x: 0
            width: root.gainRoom - 6
            y: plot.y + (1 - mb.gainShare(modelData)) * plot.height - height / 2
            horizontalAlignment: Text.AlignRight
            text: modelData > 0 ? "+" + modelData : String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.faint
            Accessible.ignored: true
        }
    }

    // The frequencies under the display.
    Repeater {
        model: [50, 100, 200, 500, 1000, 2000, 5000, 10000]

        delegate: Text {
            required property var modelData

            x: plot.x + mb.frequencyShare(modelData) * plot.width - width / 2
            y: plot.y + plot.height + 2
            text: root.frequencyLabel(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.faint
            Accessible.ignored: true
        }
    }

    Rectangle {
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

        objectName: "multibandPlot"
        x: root.gainRoom
        y: 4
        width: Math.max(0, root.width - x - root.knobsRoom - 12)
        height: Math.max(0, root.height - y - root.frequencyRoom - 4)
        clip: true
        // From the keyboard, the arrows pick a band; Tab goes on to the
        // crossovers and the gains.
        activeFocusOnTab: mb.active
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Bands of the multiband")
        Accessible.description: qsTr("The spectrum before and after it, the crossovers across it and each band's gain up and down; left and right pick a band")
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Left)
                mb.selected = mb.selected - 1;
            else if (event.key === Qt.Key_Right)
                mb.selected = mb.selected + 1;
            else
                return;
            event.accepted = true;
        }

        // The keyboard's focus on the display.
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
            objectName: "multibandSpectrumBefore"
            anchors.fill: parent
            hub: root.meters
            point: root.pointAt("before")
            active: root.meters !== null && mb.active
            colour: Qt.alpha(Theme.inkSoft, 0.16)
        }
        EqSpectrum {
            objectName: "multibandSpectrumAfter"
            anchors.fill: parent
            hub: root.meters
            point: root.pointAt("after")
            active: root.meters !== null && mb.active
            colour: Qt.alpha(root.tint, 0.26)
        }
        MultibandDisplay {
            id: display

            objectName: "multibandDisplay"
            anchors.fill: parent
            hub: root.meters
            point: root.reductionPoint
            effectId: root.editor.openId
            active: root.meters !== null && mb.active
            editor: mb
            grid: Theme.line
            region: Qt.alpha(root.tint, 0.05)
            picked: Qt.alpha(root.tint, 0.14)
            gainLine: root.ink
            taken: Qt.alpha(Theme.warning, 0.5)
            crossover: Qt.alpha(root.ink, 0.7)
        }

        // A click in a column picks its band.
        MouseArea {
            objectName: "multibandRoom"
            anchors.fill: parent
            enabled: mb.active
            onPressed: mouse => {
                mb.selected = mb.bandAt(mouse.x / width);
                mouse.accepted = true;
            }
        }

        // What each band's name and reduction say, at the foot of its column.
        Repeater {
            model: mb.bands

            delegate: Text {
                id: caption

                required property int index
                readonly property real taken: {
                    display.reduction;
                    return display.reductionOf(index);
                }

                objectName: "multibandCaption"
                x: mb.bandLeft(index) * plot.width + 6
                y: plot.height - height - 4
                width: Math.max(0, (mb.bandRight(index) - mb.bandLeft(index)) * plot.width - 12)
                elide: Text.ElideRight
                text: taken >= 0.05
                      ? qsTr("%1  -%2 dB").arg(root.bandName(index, mb.bands)).arg(taken.toFixed(1))
                      : root.bandName(index, mb.bands)
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption
                color: index === mb.selected ? Theme.ink : Theme.inkSoft
                Accessible.ignored: true
            }
        }

        // The crossovers: a line each, grabbed by a handle at its top.
        Repeater {
            model: [MultibandEditor.LowCrossover, MultibandEditor.HighCrossover]

            delegate: Rectangle {
                id: cross

                required property int modelData
                readonly property real shareX: modelData === MultibandEditor.LowCrossover ? mb.lowX
                                                                                          : mb.highX
                readonly property real hertz: modelData === MultibandEditor.LowCrossover
                    ? mb.lowCrossover : mb.highCrossover
                readonly property string valueText: root.editor.formatValue(mb.placeOf(modelData),
                                                                            hertz)
                readonly property bool heard: modelData === MultibandEditor.LowCrossover
                                              || mb.bands >= 3

                objectName: modelData === MultibandEditor.LowCrossover ? "multibandLowCrossover"
                                                                       : "multibandHighCrossover"
                visible: mb.active && heard
                enabled: mb.active && heard
                x: shareX * plot.width - width / 2
                y: 8
                width: 16
                height: 16
                radius: 8
                z: 3
                color: grip.pressed ? root.tint : Theme.surface
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : root.tint
                activeFocusOnTab: visible
                Accessible.role: Accessible.Slider
                Accessible.name: modelData === MultibandEditor.LowCrossover
                                 ? qsTr("Low crossover, %1").arg(valueText)
                                 : qsTr("High crossover, %1").arg(valueText)
                Accessible.description: qsTr("Drag it left or right, or use the arrows or the wheel")

                Text {
                    anchors.centerIn: parent
                    text: cross.modelData === MultibandEditor.LowCrossover ? "1" : "2"
                    textFormat: Text.PlainText
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    color: grip.pressed ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its frequency beside it while it is held or pointed at.
                Rectangle {
                    visible: grip.pressed || grip.containsMouse || cross.activeFocus
                    x: cross.x + cross.width + width + 4 > plot.width ? -width - 4 : cross.width + 4
                    y: -2
                    width: crossReadout.implicitWidth + 10
                    height: crossReadout.implicitHeight + 4
                    radius: Theme.radiusSmall
                    color: Theme.surface
                    border.width: 1
                    border.color: Theme.line
                    Accessible.ignored: true

                    Text {
                        id: crossReadout

                        anchors.centerIn: parent
                        text: cross.valueText
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.ink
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
                        cross.forceActiveFocus();
                        mb.grab(cross.modelData);
                        const at = mapToItem(plot, mouse.x, mouse.y);
                        offset = cross.shareX * plot.width - at.x;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = mapToItem(plot, mouse.x, mouse.y);
                        mb.move(cross.modelData, (at.x + offset) / plot.width, 0);
                    }
                    onReleased: mb.release(cross.modelData)
                    onCanceled: mb.cancel(cross.modelData)
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        mb.nudge(cross.modelData, event.angleDelta.y / 120,
                                 (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                        event.accepted = true;
                    }
                }

                Keys.onPressed: event => {
                    const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                    switch (event.key) {
                    case Qt.Key_Left:
                    case Qt.Key_Down:
                        mb.nudge(cross.modelData, -1, fine);
                        break;
                    case Qt.Key_Right:
                    case Qt.Key_Up:
                        mb.nudge(cross.modelData, 1, fine);
                        break;
                    case Qt.Key_Escape:
                        mb.cancel(cross.modelData);
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }

        // Each band's gain: a handle on its line, in the middle of its column.
        Repeater {
            model: [MultibandEditor.LowGain, MultibandEditor.MidGain, MultibandEditor.HighGain]

            delegate: Rectangle {
                id: gainHandle

                required property int modelData
                readonly property int band: modelData - MultibandEditor.LowGain
                readonly property real shareY: {
                    mb.bands;
                    return mb.gainY(band);
                }
                readonly property real columnLeft: mb.bandLeft(band)
                readonly property real columnRight: mb.bandRight(band)
                readonly property string valueText: root.editor.formatValue(mb.placeOf(modelData),
                                                                            mb.gain(band))
                // With two bands the second is the rest, and is the middle one's.
                readonly property bool heard: band < mb.bands

                objectName: "multibandGain"
                visible: mb.active && heard
                enabled: mb.active && heard
                x: Math.max(columnLeft * plot.width + 2,
                            Math.min((columnLeft + columnRight) / 2 * plot.width - width / 2,
                                     columnRight * plot.width - width - 2))
                y: shareY * plot.height - height / 2
                width: 16
                height: 16
                radius: 8
                z: 2
                color: grip.pressed ? root.tint : Theme.surface
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : root.tint
                activeFocusOnTab: visible
                Accessible.role: Accessible.Slider
                Accessible.name: qsTr("%1 band gain, %2").arg(root.bandName(band, mb.bands))
                                     .arg(valueText)
                Accessible.description: qsTr("Drag it up or down, or use the arrows or the wheel")
                onActiveFocusChanged: {
                    if (activeFocus && heard)
                        mb.selected = band;
                }

                Text {
                    anchors.centerIn: parent
                    text: root.bandName(gainHandle.band, mb.bands).charAt(0)
                    textFormat: Text.PlainText
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    color: grip.pressed ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its value beside it while it is held or pointed at.
                Rectangle {
                    visible: grip.pressed || grip.containsMouse || gainHandle.activeFocus
                    x: gainHandle.x + gainHandle.width + width + 4 > plot.width ? -width - 4
                                                                                : gainHandle.width + 4
                    y: gainHandle.y < height ? gainHandle.height : -height + 4
                    width: gainReadout.implicitWidth + 10
                    height: gainReadout.implicitHeight + 4
                    radius: Theme.radiusSmall
                    color: Theme.surface
                    border.width: 1
                    border.color: Theme.line
                    Accessible.ignored: true

                    Text {
                        id: gainReadout

                        anchors.centerIn: parent
                        text: gainHandle.valueText
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.ink
                    }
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
                        gainHandle.forceActiveFocus();
                        mb.grab(gainHandle.modelData);
                        const at = mapToItem(plot, mouse.x, mouse.y);
                        offset = gainHandle.shareY * plot.height - at.y;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = mapToItem(plot, mouse.x, mouse.y);
                        mb.move(gainHandle.modelData, 0, (at.y + offset) / plot.height);
                    }
                    onReleased: mb.release(gainHandle.modelData)
                    onCanceled: mb.cancel(gainHandle.modelData)
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        mb.nudge(gainHandle.modelData, event.angleDelta.y / 120,
                                 (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                        event.accepted = true;
                    }
                }

                Keys.onPressed: event => {
                    const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                    switch (event.key) {
                    case Qt.Key_Left:
                    case Qt.Key_Down:
                        mb.nudge(gainHandle.modelData, -1, fine);
                        break;
                    case Qt.Key_Right:
                    case Qt.Key_Up:
                        mb.nudge(gainHandle.modelData, 1, fine);
                        break;
                    case Qt.Key_Escape:
                        mb.cancel(gainHandle.modelData);
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }
    }

    // The band picked and its own knobs, beside the display.
    Item {
        id: side

        objectName: "multibandSide"
        x: plot.x + plot.width + 12
        y: 4
        width: root.knobsRoom
        height: Math.max(0, root.height - y)
        visible: mb.active

        Row {
            id: chips

            spacing: 4

            Repeater {
                model: mb.bands

                delegate: Chip {
                    required property int index

                    objectName: "multibandChip"
                    // Three words as long as the Spanish ones fit the knobs'
                    // column: small, and never wider than their share.
                    fontSize: Theme.fontSmall
                    sidePadding: 6
                    width: Math.min(implicitWidth, Math.floor((side.width - (mb.bands - 1) * chips.spacing)
                                                              / mb.bands))
                    text: root.bandName(index, mb.bands)
                    on: mb.selected === index
                    onClicked: mb.selected = index
                    Accessible.name: qsTr("%1 band").arg(text)
                }
            }
        }

        Grid {
            y: chips.height + 6
            columns: 2
            columnSpacing: 6
            rowSpacing: 4
            Accessible.role: Accessible.Grouping
            Accessible.name: qsTr("Knobs of the %1 band").arg(root.bandName(mb.selected, mb.bands))

            Repeater {
                model: [{ "place": mb.thresholdPlace(mb.selected), "name": qsTr("Threshold") },
                        { "place": mb.ratioPlace(mb.selected), "name": qsTr("Ratio") },
                        { "place": mb.gainPlace(mb.selected), "name": qsTr("Gain") },
                        { "place": mb.depthPlace(), "name": qsTr("Depth") }]

                delegate: Loader {
                    id: knobSlot

                    required property var modelData
                    // The band is named by the chip picked, so the knob's name is short.
                    readonly property var parameter: {
                        const found = root.parameterAt(modelData.place);
                        return found === undefined ? undefined
                                                   : Object.assign({}, found, { "name": modelData.name });
                    }

                    active: parameter !== undefined
                    sourceComponent: Knob {
                        objectName: "multibandKnob"
                        compact: true
                        editor: root.editor
                        parameter: knobSlot.parameter
                        value: root.editor.openValues[knobSlot.modelData.place] ?? 0
                        tint: root.ink
                    }
                }
            }
        }
    }
}
