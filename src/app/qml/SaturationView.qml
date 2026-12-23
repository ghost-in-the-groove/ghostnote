// SPDX-License-Identifier: AGPL-3.0-or-later
// A saturation's own view (ADR-0444): its transfer curve, the sample going in
// across and the sample coming out up, with the level of the sound on it, and
// beside it the harmonics a sine at that level comes out with. The curve is of
// one band, said above it, which the chips pick when the sound is split. Its
// knee is a handle on the curve, dragged as the knobs are (heard at once, one
// undo step when let go, Escape gives back); from the keyboard Tab reaches it
// and the arrows and the wheel move it. When the sound is split, the spectrum
// of the sound before and after is drawn under them with the bands as columns
// and the splits as handles dragged across it (ADR-0465), as the multiband's
// crossovers are; a click in a column picks the band the curve is of.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The window's meters; none, nothing moves.
    property MeterHub meters: null
    /// The point after the chain, as the meters name it ("track:2").
    property string chainPoint
    property color tint: Theme.accent

    readonly property int levelRoom: 30
    readonly property int headRoom: 24
    readonly property int footRoom: 18
    /// The room the splits' display takes under the rest, only while the sound
    /// is split; the view above it keeps its size.
    readonly property int splitsRoom: sat.bands > 1 ? 88 : 0
    readonly property real plotHeight: Math.max(0, height - headRoom - footRoom - 18 - splitsRoom)
    /// The point inside the chain before the open saturation: "<chain>:before:<id>".
    readonly property string beforePoint: root.editor.openId > 0
        ? root.editor.meterPoint(root.chainPoint, "before") : ""
    readonly property var bandNames: sat.bands === 3 ? [qsTr("Lows"), qsTr("Mids"), qsTr("Highs")]
                                                      : [qsTr("Lows"), qsTr("Rest")]
    readonly property var harmonicNames: [qsTr("1st"), qsTr("2nd"), qsTr("3rd"), qsTr("4th"),
                                          qsTr("5th"), qsTr("6th"), qsTr("7th"), qsTr("8th")]

    function bandName(i) {
        return i >= 0 && i < bandNames.length ? bandNames[i] : "";
    }
    /// A frequency as a label on the axis: "500", "2k".
    function frequencyLabel(hz) {
        return hz >= 1000 ? (hz / 1000) + "k" : String(hz);
    }
    function gridText(value) {
        return Math.abs(value) < 1e-9 ? "0" : String(Number(value.toFixed(2)));
    }
    // What the harmonics say, in words, for a screen reader.
    function harmonicsText() {
        // Compiled, a value a binding only reads is no dependency of it: each
        // binding here uses the one it runs again for.
        if (isNaN(sat.harmonicsLevel))
            return "";
        const parts = [];
        for (let n = 1; n <= 8; ++n) {
            const level = sat.harmonicLevel(n);
            parts.push(harmonicNames[n - 1] + " " + (level <= -119 ? qsTr("none")
                                                                   : level.toFixed(0) + " dB"));
        }
        return parts.join(", ");
    }

    implicitHeight: 200 + splitsRoom
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Saturation")

    SaturationEditor {
        id: sat

        objectName: "saturationEditor"
        editor: root.editor
    }

    // The splits of the bands, their gesture held as the multiband's are.
    SaturationSplitEditor {
        id: splits

        objectName: "saturationSplitEditor"
        editor: root.editor
        selected: sat.band
    }

    // ---- Which band the curve is of ----------------------------------------------------
    Row {
        id: bandRow

        x: transfer.x
        y: 2
        height: root.headRoom - 4
        spacing: 6

        Repeater {
            model: sat.bands > 1 ? sat.bands : 0

            delegate: Rectangle {
                id: chip

                required property int index
                readonly property bool chosen: sat.band === (sat.bands === 3 ? index : (index === 0 ? 0 : 1))
                readonly property int bandIndex: sat.bands === 3 ? index : (index === 0 ? 0 : 1)

                objectName: "saturationBand" + bandIndex
                height: bandRow.height
                width: chipLabel.implicitWidth + 16
                radius: height / 2
                color: chosen ? Qt.alpha(root.tint, 0.22) : "transparent"
                border.width: activeFocus ? 2 : 1
                border.color: activeFocus ? Theme.accentInk : chosen ? root.tint : Theme.line
                activeFocusOnTab: true
                Accessible.role: Accessible.RadioButton
                Accessible.name: root.bandName(index)
                Accessible.checked: chosen
                Accessible.onPressAction: sat.band = bandIndex

                Text {
                    id: chipLabel

                    anchors.centerIn: parent
                    text: root.bandName(chip.index)
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: chip.chosen ? Theme.ink : Theme.inkSoft
                    Accessible.ignored: true
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        chip.forceActiveFocus();
                        sat.band = chip.bandIndex;
                    }
                }
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Space || event.key === Qt.Key_Return
                            || event.key === Qt.Key_Enter) {
                        sat.band = chip.bandIndex;
                        event.accepted = true;
                    }
                }
            }
        }
    }

    Text {
        objectName: "saturationCurveOf"
        x: transfer.x + (sat.bands > 1 ? bandRow.width + 10 : 0)
        y: 2
        height: root.headRoom - 4
        width: Math.max(0, harmonics.x + harmonics.width - x)
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        text: {
            const style = root.editor.formatValue(sat.styleParameter, sat.style);
            if (sat.bands === 1)
                return qsTr("Curve of the whole sound, %1").arg(style);
            return qsTr("Curve of the %1 band, %2")
                       .arg(root.bandName(sat.bands === 3 ? sat.band : (sat.band === 0 ? 0 : 1)).toLowerCase())
                       .arg(style);
        }
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    // ---- The transfer curve ----------------------------------------------------------
    Repeater {
        model: {
            return sat.top > 0 ? sat.gridOutputs() : [];
        }

        delegate: Text {
            required property var modelData

            x: transfer.x - width - 4
            y: sat.top > 0 ? transfer.y + sat.yOf(modelData) * transfer.height - height / 2 : 0
            horizontalAlignment: Text.AlignRight
            text: root.gridText(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Repeater {
        model: [-1, 0, 1]

        delegate: Text {
            required property var modelData

            x: transfer.x + sat.xOf(modelData) * transfer.width - width / 2
            y: transfer.y + transfer.height + 1
            text: root.gridText(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Rectangle {
        x: transfer.x
        y: transfer.y
        width: transfer.width
        height: transfer.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    SaturationTransfer {
        id: transfer

        objectName: "saturationTransfer"
        x: root.levelRoom
        y: root.headRoom
        height: Math.max(0, root.plotHeight)
        width: Math.max(0, Math.min(height, root.width * 0.5 - root.levelRoom))
        editor: sat
        hub: root.meters
        point: root.beforePoint
        active: root.meters !== null && sat.active
        grid: Theme.line
        curve: root.editor.openBypassed || !sat.heard ? Theme.faint : root.tint
        dot: Theme.ink
        thickness: 1.75
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Saturation transfer curve")
        Accessible.description: qsTr("Sample in across, sample out up")

        // The knee of the curve: where the drive takes the gain into it to 1.
        Rectangle {
            id: handle

            // The least room from the middle the handle keeps, so that a hard
            // drive does not bury it in the axis.
            readonly property real room: 14
            readonly property real inputX: Math.min(1, Math.max(sat.kneeSize,
                                                                transfer.width > 0 ? room / (transfer.width / 2) : 0))
            readonly property real shareX: sat.xOf(inputX)
            readonly property real shareY: {
                return sat.top > 0 && isFinite(sat.drive) ? sat.yOf(sat.outputAt(inputX)) : 0;
            }
            readonly property string valueText: root.editor.formatValue(sat.driveParameter, sat.drive)

            objectName: "saturationDrive"
            visible: sat.active
            enabled: sat.active
            x: shareX * transfer.width - width / 2
            y: Math.max(-height / 2, Math.min(transfer.height - height / 2, shareY * transfer.height - height / 2))
            width: 16
            height: 16
            radius: 8
            z: 2
            color: grip.pressed ? root.tint : Theme.surface
            border.width: activeFocus ? 2 : 1.5
            border.color: activeFocus ? Theme.accentInk : root.tint
            activeFocusOnTab: sat.active
            Accessible.role: Accessible.Slider
            Accessible.name: qsTr("Drive, %1").arg(valueText)
            Accessible.description: qsTr("Drag it on the curve, or use the arrows or the wheel: up and right raise it")

            Text {
                anchors.centerIn: parent
                text: qsTr("D")
                textFormat: Text.PlainText
                font.pixelSize: 9
                font.weight: Font.DemiBold
                color: grip.pressed ? Theme.accentText : root.tint
                Accessible.ignored: true
            }

            // Its value beside it while it is held or pointed at.
            Rectangle {
                visible: grip.pressed || grip.containsMouse || handle.activeFocus
                x: handle.x + handle.width + width + 4 > transfer.width ? -width - 4 : handle.width + 4
                y: handle.y < height ? handle.height : -height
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
                    text: qsTr("Drive %1").arg(handle.valueText)
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.ink
                }
            }

            MouseArea {
                id: grip

                property real startX

                anchors.fill: parent
                anchors.margins: -4
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeHorCursor
                onPressed: mouse => {
                    handle.forceActiveFocus();
                    sat.grab();
                    startX = mapToItem(transfer, mouse.x, mouse.y).x;
                }
                onPositionChanged: mouse => {
                    if (!pressed)
                        return;
                    sat.move((mapToItem(transfer, mouse.x, mouse.y).x - startX) / (transfer.width / 2));
                }
                onReleased: sat.release()
                onCanceled: sat.cancel()
            }

            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => {
                    sat.nudge(event.angleDelta.y / 120,
                              (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                    event.accepted = true;
                }
            }

            Keys.onPressed: event => {
                const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                switch (event.key) {
                case Qt.Key_Escape:
                    // A drag given back; with none, the key is not ours.
                    if (!sat.held)
                        return;
                    sat.cancel();
                    break;
                case Qt.Key_Left:
                case Qt.Key_Down:
                    sat.nudge(-1, fine);
                    break;
                case Qt.Key_Right:
                case Qt.Key_Up:
                    sat.nudge(1, fine);
                    break;
                default:
                    return;
                }
                event.accepted = true;
            }
        }
    }

    // ---- The harmonics ----------------------------------------------------------------
    Text {
        objectName: "saturationHarmonicsCaption"
        x: harmonics.x
        y: transfer.y - 1
        width: harmonics.width
        height: 14
        elide: Text.ElideRight
        text: sat.harmonicsLive ? qsTr("Harmonics of a sine at %1 dB, the level now").arg(sat.harmonicsLevel.toFixed(1))
                                : qsTr("Harmonics of a sine at %1 dB").arg(sat.harmonicsLevel.toFixed(1))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    Repeater {
        model: [0, -24, -48, -72]

        delegate: Text {
            required property var modelData

            x: harmonics.x - width - 4
            y: harmonics.y + (1 - (modelData + 72) / 72) * harmonics.height - height / 2
            horizontalAlignment: Text.AlignRight
            text: String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    SaturationHarmonics {
        id: harmonics

        objectName: "saturationHarmonics"
        x: transfer.x + transfer.width + 44
        y: transfer.y + 16
        width: Math.max(0, root.width - x - 14)
        height: Math.max(0, transfer.height - 16)
        editor: sat
        grid: Theme.line
        bar: Qt.alpha(root.tint, 0.85)
        fundamental: Qt.alpha(Theme.inkSoft, 0.4)
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Harmonics added by the saturation")
        Accessible.description: root.harmonicsText()
    }

    Repeater {
        model: root.harmonicNames

        delegate: Text {
            required property int index
            required property string modelData

            x: harmonics.x + (index + 0.5) * harmonics.width / 8 - width / 2
            y: harmonics.y + harmonics.height + 1
            text: modelData
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    // ---- The splits on the spectrum ---------------------------------------------------
    Item {
        id: splitsArea

        objectName: "saturationSplits"
        visible: splits.bands > 1
        x: transfer.x
        y: root.height - root.splitsRoom + 2
        width: Math.max(0, root.width - x - 14)
        height: Math.max(0, root.splitsRoom - 2)

        Rectangle {
            anchors.fill: splitsPlot
            radius: Theme.radiusSmall
            color: Qt.alpha(Theme.ink, 0.035)
            border.width: 1
            border.color: Theme.line
        }

        Item {
            id: splitsPlot

            objectName: "saturationSplitsPlot"
            width: parent.width
            height: Math.max(0, parent.height - 20)
            clip: true
            // From the keyboard, the arrows pick a band; Tab goes on to the
            // splits.
            activeFocusOnTab: splits.active && splitsArea.visible
            Accessible.role: Accessible.Chart
            Accessible.name: qsTr("Bands of the saturation")
            Accessible.description: qsTr("The spectrum before and after it, split into bands by the splits across it; left and right pick the band whose curve shows")
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Left)
                    sat.band = Math.max(0, sat.band - 1);
                else if (event.key === Qt.Key_Right)
                    sat.band = Math.min(splits.bands - 1, sat.band + 1);
                else
                    return;
                event.accepted = true;
            }

            // The keyboard's focus on the display.
            Rectangle {
                anchors.fill: parent
                visible: splitsPlot.activeFocus
                color: "transparent"
                radius: Theme.radiusSmall
                border.width: 2
                border.color: Theme.accentInk
                z: 5
                Accessible.ignored: true
            }

            EqSpectrum {
                objectName: "saturationSpectrumBefore"
                anchors.fill: parent
                hub: root.meters
                point: root.beforePoint
                active: root.meters !== null && splits.active && splitsArea.visible
                colour: Qt.alpha(Theme.inkSoft, 0.16)
            }
            EqSpectrum {
                objectName: "saturationSpectrumAfter"
                anchors.fill: parent
                hub: root.meters
                point: root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, "after") : ""
                active: root.meters !== null && splits.active && splitsArea.visible
                colour: Qt.alpha(root.tint, 0.26)
            }
            SaturationSplits {
                objectName: "saturationSplitsDisplay"
                anchors.fill: parent
                editor: splits
                grid: Theme.line
                region: Qt.alpha(root.tint, 0.05)
                picked: Qt.alpha(root.tint, 0.14)
                split: Qt.alpha(root.editor.openBypassed ? Theme.faint : root.tint, 0.7)
            }

            // A click in a column picks its band.
            MouseArea {
                objectName: "saturationSplitsRoom"
                anchors.fill: parent
                enabled: splits.active
                onPressed: mouse => {
                    sat.band = splits.bandAt(mouse.x / width);
                    mouse.accepted = true;
                }
            }

            // The name of each band at the foot of its column.
            Repeater {
                model: splits.bands > 1 ? splits.bands : 0

                delegate: Text {
                    required property int index

                    objectName: "saturationSplitsCaption"
                    x: splits.bandLeft(index) * splitsPlot.width + 6
                    y: splitsPlot.height - height - 4
                    width: Math.max(0, (splits.bandRight(index) - splits.bandLeft(index)) * splitsPlot.width - 12)
                    elide: Text.ElideRight
                    text: root.bandName(index)
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: index === sat.band ? Theme.ink : Theme.inkSoft
                    Accessible.ignored: true
                }
            }

            Repeater {
                model: [SaturationSplitEditor.LowSplit, SaturationSplitEditor.HighSplit]

                delegate: CrossoverHandle {
                    id: split

                    required property int modelData
                    readonly property bool low: modelData === SaturationSplitEditor.LowSplit

                    objectName: low ? "saturationLowSplit" : "saturationHighSplit"
                    handles: splits
                    editor: root.editor
                    display: splitsPlot
                    handle: modelData
                    place: splits.placeOf(modelData)
                    shareX: low ? splits.lowX : splits.highX
                    hertz: low ? splits.lowSplit : splits.highSplit
                    label: low ? "1" : "2"
                    tint: root.tint
                    heard: low || splits.bands >= 3
                    Accessible.name: low ? qsTr("Low split, %1").arg(valueText)
                                         : qsTr("High split, %1").arg(valueText)
                }
            }
        }

        // The frequencies under the display.
        Repeater {
            model: [50, 100, 200, 500, 1000, 2000, 5000, 10000]

            delegate: Text {
                required property var modelData

                x: splits.frequencyShare(modelData) * splitsPlot.width - width / 2
                y: splitsPlot.height + 2
                text: root.frequencyLabel(modelData)
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                Accessible.ignored: true
            }
        }
    }

    // The values in words, and what the curve is not.
    Text {
        objectName: "saturationCaption"
        x: transfer.x
        y: transfer.y + transfer.height + 14
        width: Math.max(0, root.width - x - 8)
        elide: Text.ElideRight
        text: {
            let line = qsTr("Drive %1   Bends from %2 dB")
                           .arg(root.editor.formatValue(sat.driveParameter, sat.drive))
                           .arg(sat.kneeDb.toFixed(1));
            if (!sat.heard)
                line += "   " + qsTr("This band is not heard: it is muted or left out by a solo");
            else if (sat.filtered)
                line += "   " + qsTr("The curve is the shaper alone: tone, cuts, dynamics and the style's filters are not on it");
            return line;
        }
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
}
