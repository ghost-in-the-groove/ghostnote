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

    readonly property int levelRoom: 28
    readonly property int captionRoom: 18
    readonly property real plotHeight: Math.max(0, height - 4 - captionRoom - 8)
    /// The point inside the chain (or the rig) at the open limiter.
    function pointAt(side) {
        return root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, side) : "";
    }
    readonly property string reductionPoint: root.editor.openId > 0
        ? root.editor.reductionPoint(root.chainPoint) : ""
    /// A loudness or a peak as written, "-" for nothing yet.
    function written(value, unit) {
        return isFinite(value) ? value.toFixed(1) + " " + unit : "-";
    }
    readonly property bool overCeiling: isFinite(numbers.truePeak) && lim.active
        && numbers.truePeak > lim.ceiling + 0.05

    implicitHeight: 200
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Limiter")

    LimiterEditor {
        id: lim

        objectName: "limiterEditor"
        editor: root.editor
    }

    // ---- The levels scrolling past ----------------------------------------------
    Repeater {
        model: [0, -12, -24, -36, -48]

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
        y: 4
        width: Math.max(0, root.width * 0.64 - root.levelRoom)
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

    // The ceiling's handle, on its line at the right end of the history.
    Rectangle {
        id: handle

        objectName: "limiterCeiling"
        readonly property string valueText: root.editor.formatValue(1, lim.ceiling)

        visible: lim.active
        enabled: lim.active
        x: history.x + history.width - width - 4
        y: history.y + lim.ceilingY * history.height - height / 2
        width: 40
        height: 16
        radius: 8
        z: 2
        color: grip.pressed ? root.tint : Theme.surface
        border.width: activeFocus ? 2 : 1.5
        border.color: activeFocus ? Theme.accentInk : root.tint
        activeFocusOnTab: lim.active
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Ceiling, %1").arg(valueText)
        Accessible.description: qsTr("Drag it up or down, or use the arrows or the wheel")

        Text {
            anchors.centerIn: parent
            text: handle.valueText
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: grip.pressed ? Theme.accentText : Theme.ink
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
            case Qt.Key_Escape:
                lim.cancel(LimiterEditor.Ceiling);
                break;
            default:
                return;
            }
            event.accepted = true;
        }
    }

    // The legend under the history.
    Row {
        x: history.x
        y: history.y + history.height + 4
        spacing: 12

        Repeater {
            model: [{ "name": qsTr("Before"), "colour": Qt.alpha(Theme.inkSoft, 0.5) },
                    { "name": qsTr("Out"), "colour": root.tint },
                    { "name": qsTr("Reduction"), "colour": Theme.warning },
                    { "name": qsTr("Ceiling"), "colour": Theme.ink }]

            delegate: Row {
                required property var modelData

                spacing: 4

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8
                    height: 8
                    radius: 2
                    color: parent.modelData.colour
                    Accessible.ignored: true
                }
                Text {
                    text: parent.modelData.name
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
            }
        }
    }

    // ---- The numbers ------------------------------------------------------------------
    MeterNumbers {
        id: numbers

        objectName: "limiterNumbers"
        hub: root.meters
        point: root.pointAt("after")
        active: root.meters !== null && lim.active
    }

    Column {
        id: readouts

        objectName: "limiterReadouts"
        x: history.x + history.width + 18
        y: 4
        width: Math.max(0, root.width - x - 12)
        spacing: 6
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("Loudness and peaks out")

        Repeater {
            model: [
                { "name": qsTr("Momentary"),
                  "value": root.written(numbers.momentary, qsTr("LUFS")), "warn": false },
                { "name": qsTr("Integrated"),
                  "value": root.written(numbers.integrated, qsTr("LUFS")), "warn": false },
                { "name": qsTr("True peak"),
                  "value": root.written(numbers.truePeak, qsTr("dBTP")),
                  "warn": root.overCeiling },
                { "name": qsTr("Ceiling"),
                  "value": root.editor.formatValue(1, lim.ceiling), "warn": false },
                { "name": qsTr("Reduction"),
                  "value": qsTr("%1 dB").arg((-history.reductionNow).toFixed(1)), "warn": false }
            ]

            delegate: Row {
                required property var modelData

                width: readouts.width
                spacing: 8

                Text {
                    width: Math.min(78, parent.width * 0.4)
                    text: parent.modelData.name
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                Text {
                    width: parent.width - parent.spacing - Math.min(78, parent.width * 0.4)
                    horizontalAlignment: Text.AlignRight
                    text: parent.modelData.value
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontCaption
                    font.weight: parent.modelData.warn ? Font.DemiBold : Font.Normal
                    color: parent.modelData.warn ? Theme.warning : Theme.ink
                    Accessible.name: qsTr("%1, %2").arg(parent.modelData.name)
                        .arg(parent.modelData.value)
                }
            }
        }
    }

    // Whether what comes out holds under the ceiling, in words.
    Text {
        objectName: "limiterCaption"
        x: readouts.x
        y: history.y + history.height + 4
        width: readouts.width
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
