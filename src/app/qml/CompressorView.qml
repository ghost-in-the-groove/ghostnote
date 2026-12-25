// SPDX-License-Identifier: AGPL-3.0-or-later
// A compressor's own view (ADR-0442): the level in, the level out and the gain
// reduction scrolling past, and beside them its transfer curve with the live
// level on it. The threshold and the ratio are handles on the curve, dragged
// as the knobs are (heard at once, one undo step when let go); from the
// keyboard Tab goes from one to the other, the arrows and the wheel move it.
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
    /// Compact and too narrow for both, the curve alone shows.
    readonly property bool wide: width >= 170
    readonly property real curveWidth: wide ? Math.min(height, width * 0.42) : width
    /// Two lines of room where the sentence under the curve takes two.
    readonly property int captionRoom: caption.lineCount > 1 ? 32 : 18
    readonly property real plotHeight: compact ? height
                                               : Math.max(0, height - 4 - captionRoom - 8)
    /// The point inside the chain at the open compressor: "<chain>:before:<id>".
    function pointAt(side) {
        return root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, side) : "";
    }
    /// The point whose reading carries the gain reduction: the chain's, or a
    /// rig's output.
    readonly property string reductionPoint: root.editor.openId > 0
        ? root.editor.reductionPoint(root.chainPoint) : ""

    /// Every how many of the levels across the curve are written, so that
    /// they stand apart however narrow it is.
    readonly property int acrossStep: {
        // Compiled, a value a binding only reads is no dependency of it.
        const gap = isFinite(comp.top) ? transfer.width * (comp.xOf(-36) - comp.xOf(-48)) : 0;
        const room = digits.advanceWidth("-48") + 4;
        return gap >= room ? 1 : gap * 2 >= room ? 2 : 4;
    }

    FontMetrics {
        id: digits

        font.pixelSize: Theme.fontCaption
    }

    function point(place, on) {
        if (on)
            root.pointed = place;
        else if (root.pointed === place)
            root.pointed = -1;
    }

    implicitHeight: 200
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Compressor")

    CompressorEditor {
        id: comp

        objectName: "compressorEditor"
        editor: root.editor
    }
    HeldDrag {
        held: comp.held >= 0
        onEscaped: comp.cancel(comp.held)
    }

    // ---- The levels scrolling past ----------------------------------------------
    Repeater {
        model: root.compact ? [] : [0, -12, -24, -36, -48]

        delegate: Text {
            required property var modelData

            x: 0
            width: root.levelRoom - 6
            y: history.y + (1 - comp.levelShare(modelData)) * history.height - height / 2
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
        active: root.meters !== null && comp.active
    }
    MeterAsk {
        hub: root.meters
        point: root.pointAt("after")
        active: root.meters !== null && comp.active
    }

    CompressorHistory {
        id: history

        objectName: "compressorHistory"
        visible: !root.compact || root.wide
        x: root.levelRoom
        y: root.compact ? 0 : 4
        width: Math.max(0, root.compact ? root.width - root.curveWidth - 1
                                        : root.width * 0.58 - root.levelRoom)
        height: root.plotHeight
        hub: root.meters
        point: root.reductionPoint
        before: root.pointAt("before")
        after: root.pointAt("after")
        effectId: root.editor.openId
        active: root.meters !== null && comp.active && (!root.compact || root.wide)
        example: comp
        threshold: comp.threshold
        grid: Qt.alpha(Theme.line, root.enabled ? 1 : 0.35)
        input: Qt.alpha(Theme.inkSoft, 0.16)
        output: Qt.alpha(root.tint, root.compact ? 0.08 : 0.26)
        outputLine: root.editor.openBypassed ? Theme.faint : root.tint
        reduction: Qt.alpha(Theme.warning, 0.5)
        mark: Qt.alpha(Theme.inkSoft, 0.7)
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Level in, level out and gain reduction")
        Accessible.description: qsTr("The last eight seconds")
    }

    Text {
        objectName: "compressorReduction"
        visible: !root.compact || (root.wide && history.reductionNow > 0.1)
        x: root.compact ? 6 : history.x + history.width - width - 6
        y: history.y + 4
        text: root.compact ? qsTr("−%1 dB").arg(history.reductionNow.toLocaleString(Qt.locale(), "f", 1))
                           : qsTr("Reduction %1 dB").arg((-history.reductionNow).toLocaleString(Qt.locale(), "f", 1))
        textFormat: Text.PlainText
        font.pixelSize: root.compact ? Theme.fontSmall : Theme.fontCaption
        color: root.compact ? Theme.solo : Theme.inkSoft
        Accessible.ignored: true
    }

    ExampleMark {
        history: history
    }

    // The legend under the history.
    PlotLegend {
        id: legend

        visible: !root.compact
        x: history.x
        y: history.y + history.height + 4
        entries: [{ "name": qsTr("In"), "colour": Qt.alpha(Theme.inkSoft, 0.5) },
                  { "name": qsTr("Out"), "colour": root.tint },
                  { "name": qsTr("Reduction"), "colour": Theme.warning }]
    }

    // ---- The transfer curve ----------------------------------------------------------
    Repeater {
        model: {
            // Compiled, a value a binding only reads is no dependency of it: each
            // binding here uses the one it runs again for.
            return !root.compact && isFinite(comp.top) ? comp.gridLevels() : [];
        }

        delegate: Text {
            required property var modelData

            x: transfer.x - width - 4
            y: isFinite(comp.top) ? transfer.y + comp.yOf(modelData) * transfer.height - height / 2 : 0
            horizontalAlignment: Text.AlignRight
            text: modelData > 0 ? "+" + modelData : String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Repeater {
        model: root.compact ? [] : [-48, -36, -24, -12, 0]

        delegate: Text {
            required property var modelData
            required property int index

            objectName: "compressorAcross"
            visible: index % root.acrossStep === 0
            x: transfer.x + comp.xOf(modelData) * transfer.width - width / 2
            y: transfer.y + transfer.height + 1
            text: String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    // Compact: the line between the history and the curve.
    Rectangle {
        visible: root.compact && root.wide
        x: transfer.x - 1
        width: 1
        height: root.height
        color: Theme.line
        Accessible.ignored: true
    }

    Rectangle {
        visible: !root.compact
        x: transfer.x
        y: transfer.y
        width: transfer.width
        height: transfer.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    CompressorTransfer {
        id: transfer

        objectName: "compressorTransfer"
        x: root.compact ? root.width - root.curveWidth : history.x + history.width + 34
        y: root.compact ? 0 : 4
        height: Math.max(0, root.compact ? root.height : root.plotHeight - 12)
        width: Math.max(0, root.compact ? root.curveWidth : Math.min(height, root.width - x - 14))
        editor: comp
        hub: root.meters
        point: root.pointAt("before")
        active: root.meters !== null && comp.active
        grid: Qt.alpha(Theme.line, root.enabled ? 1 : 0.35)
        curve: root.editor.openBypassed ? Theme.faint : root.tint
        dot: Theme.ink
        thickness: 1.75
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Compressor transfer curve")
        Accessible.description: qsTr("Level in across, level out up, in dB")

        Repeater {
            model: [{ "handle": CompressorEditor.Threshold }, { "handle": CompressorEditor.Ratio }]

            delegate: PlotHandle {
                id: handle

                required property var modelData
                readonly property bool isThreshold: modelData.handle === CompressorEditor.Threshold
                readonly property int place: isThreshold ? 0 : 1

                objectName: isThreshold ? "compressorThreshold" : "compressorRatio"
                area: transfer
                at: Qt.point(isThreshold ? comp.thresholdX : comp.ratioX,
                             isThreshold ? comp.thresholdY : comp.ratioY)
                kept: root.compact
                shown: isThreshold || comp.ratioHandle
                lit: root.litHandle === place
                tint: root.tint
                letter: isThreshold ? qsTr("T", "threshold handle") : qsTr("R", "ratio handle")
                valueText: isThreshold ? root.editor.formatValue(0, comp.threshold)
                                       : root.editor.formatValue(1, comp.ratio)
                cursor: isThreshold ? Qt.SizeHorCursor : Qt.SizeVerCursor
                bubbleKept: root.compact
                bubbleRoom: Qt.rect(-transfer.x, 0, root.width, root.height)
                onTouchedChanged: root.point(place, touched)
                onGrabbed: comp.grab(modelData.handle)
                onMoved: (across, down) => comp.move(modelData.handle, across, down)
                onReleased: comp.release(modelData.handle)
                onCancelled: comp.cancel(modelData.handle)
                onNudged: (across, up, fine) => comp.nudge(modelData.handle, across + up, fine)
                Accessible.name: isThreshold ? qsTr("Threshold, %1").arg(valueText)
                                             : qsTr("Ratio, %1").arg(valueText)
                Accessible.description: qsTr("Drag it on the curve, or use the arrows or the wheel")
            }
        }
    }

    // The values and what they take off a full-scale level, in words.
    Text {
        id: caption

        objectName: "compressorCaption"
        visible: !root.compact
        // Beside the legend's last word at most, which longer words (a
        // translation's) push past the curve's left edge in a narrow view.
        x: Math.max(transfer.x, legend.x + legend.width)
        y: transfer.y + transfer.height + 14
        width: Math.max(0, root.width - x - 8)
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        elide: Text.ElideRight
        text: qsTr("Threshold %1   Ratio %2   Takes off %3 dB at 0")
                  .arg(root.editor.formatValue(0, comp.threshold))
                  .arg(root.editor.formatValue(1, comp.ratio))
                  .arg(comp.reductionAtTop.toLocaleString(Qt.locale(), "f", 1))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
}
