// SPDX-License-Identifier: AGPL-3.0-or-later
// A utility's own view (ADR-0449): the stereo image as a band whose edge is
// the width, a strip with where the correlation of the sides stands before and
// after it, and the frequency below which the lows are mono on a logarithmic
// axis; the gain, the swap, the phase and the mono switch read at a glance beside
// them. The width and the lows are handles, dragged across as the knobs are
// (heard at once, one undo step when let go); from the keyboard Tab goes from
// one to the other, the arrows and the wheel move it, Escape gives a drag back.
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
    /// The drawing alone, for a small place: no numbers round it, no legend.
    property bool compact: false
    /// The parameter whose handle the host lights, -1 for none.
    property int litHandle: -1
    /// The parameter of the handle under the pointer or held, -1 for none.
    readonly property int touchedPlace: pointed
    property int pointed: -1

    readonly property int plotX: compact ? 0 : 12
    readonly property real plotWidth: compact ? width
                                              : Math.max(0, Math.min(width * 0.6, 520) - plotX)
    /// The line the correlation's name takes for itself when it does not fit
    /// between the two ends: the image above gives it the room.
    readonly property real captionLine: !compact && opposed.width + named.implicitWidth + same.width + 16 > field.width
                                        ? Math.ceil(named.implicitHeight) : 0
    function pointAt(side) {
        return root.editor.openId > 0 ? root.editor.meterPoint(root.chainPoint, side) : "";
    }

    function point(place, on) {
        if (on)
            root.pointed = place;
        else if (root.pointed === place)
            root.pointed = -1;
    }

    implicitHeight: 170
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Utility")

    UtilityEditor {
        id: util

        objectName: "utilityEditor"
        editor: root.editor
    }
    HeldDrag {
        held: util.held >= 0
        onEscaped: util.cancel(util.held)
    }

    // A handle on one of the displays, dragged across, its value above it.
    component Grip: PlotHandle {
        required property UtilityEditor handles
        required property int which
        required property string name
        /// Whether its value must stay inside a view with no room above.
        property bool bounded: false

        y: area.height / 2 - height / 2
        shown: handles.active
        bubbleX: within((width - bubble.width) / 2, -x, area.width - x - bubble.width)
        bubbleY: bounded && area.y + y < bubble.height + 3 ? height + 3 : -bubble.height - 3
        onGrabbed: handles.grab(which)
        onMoved: across => handles.move(which, across, 0)
        onReleased: handles.release(which)
        onCancelled: handles.cancel(which)
        onNudged: (across, up, fine) => handles.nudge(which, across + up, fine)
        Accessible.name: qsTr("%1, %2").arg(name).arg(valueText)
        Accessible.description: qsTr("Drag it across, or use the arrows or the wheel")
    }

    // ---- The image: the width ---------------------------------------------------
    Item {
        id: image

        objectName: "utilityImage"
        x: root.plotX
        y: root.compact ? 0 : 20
        width: root.plotWidth
        height: root.compact ? Math.max(0, field.y - 2) : 40 - root.captionLine
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Stereo image, width %1").arg(root.editor.formatValue(3, util.width))

        Rectangle {
            visible: !root.compact
            anchors.fill: parent
            radius: Theme.radiusSmall
            color: Qt.alpha(Theme.ink, 0.035)
            border.width: 1
            border.color: Theme.line
        }
        Rectangle {
            x: image.width / 2
            width: 1
            height: image.height
            color: Theme.line
        }
        // The band the image takes: from the centre out to the handle each way.
        Rectangle {
            readonly property real half: Math.max(1, (util.widthX - 0.5) * image.width)

            x: image.width / 2 - half
            y: 8
            width: 2 * half
            height: image.height - 16
            radius: height / 2
            color: Qt.alpha(root.editor.openBypassed ? Theme.faint : root.tint, 0.28)
            border.width: 1
            border.color: root.editor.openBypassed ? Theme.faint : root.tint
            Accessible.ignored: true
        }
        // The same on the other side, to be seen as the edge.
        Rectangle {
            x: (1 - util.widthX) * image.width - 3
            y: image.height / 2 - 3
            width: 6
            height: 6
            radius: 3
            color: root.editor.openBypassed ? Theme.faint : root.tint
            Accessible.ignored: true
        }

        Grip {
            objectName: "utilityWidth"
            bounded: root.compact
            lit: root.litHandle === 3
            onTouchedChanged: root.point(3, touched)
            kept: root.compact
            handles: util
            tint: root.tint
            which: UtilityEditor.Width
            area: image
            at: Qt.point(util.widthX, 0.5)
            name: qsTr("Width")
            valueText: root.editor.formatValue(3, util.width)
        }
    }

    Text {
        visible: !root.compact
        x: image.x
        y: 4
        text: qsTr("Width %1").arg(root.editor.formatValue(3, util.width))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
    Text {
        visible: !root.compact
        x: image.x + 4
        y: image.y + image.height + 2
        text: qsTr("L")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
    Text {
        visible: !root.compact
        x: image.x + image.width - width - 4
        y: image.y + image.height + 2
        text: qsTr("R")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    // ---- The correlation before and after ---------------------------------------
    MeterAsk {
        hub: root.meters
        point: root.pointAt("before")
        active: root.meters !== null && util.active
    }

    UtilityCorrelation {
        id: field

        objectName: "utilityCorrelation"
        x: image.x
        y: root.compact ? lowsAxis.y - height - 2 : image.y + image.height + 16
        width: image.width
        height: root.compact ? 12 : 20
        hub: root.meters
        point: root.pointAt("after")
        before: root.pointAt("before")
        active: root.meters !== null && util.active
        grid: Theme.line
        afterDot: root.editor.openBypassed ? Theme.faint : root.tint
        beforeDot: Theme.inkSoft
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Correlation of the sides, before and after")
        Accessible.description: qsTr("Opposed at the left, the same at the right")
    }
    Text {
        id: opposed

        visible: !root.compact
        x: field.x
        y: field.y + field.height + 1
        text: qsTr("Opposed")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
    Text {
        id: named

        visible: !root.compact
        x: field.x + (field.width - width) / 2
        y: field.y + field.height + 1 + root.captionLine
        width: Math.min(implicitWidth, field.width)
        elide: Text.ElideRight
        text: qsTr("Correlation, before and after")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
    Text {
        id: same

        visible: !root.compact
        x: field.x + field.width - width
        y: field.y + field.height + 1
        text: qsTr("The same")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    // ---- The lows ------------------------------------------------------------------
    Item {
        id: lowsAxis

        objectName: "utilityLows"
        x: image.x
        y: root.compact ? root.height - height : field.y + field.height + 30 + root.captionLine
        width: image.width
        height: 20
        Accessible.role: Accessible.Chart
        Accessible.name: util.lows > 0
            ? qsTr("Lows mono below %1").arg(root.editor.formatValue(5, util.lows))
            : qsTr("Lows not made mono")

        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusSmall
            color: Qt.alpha(Theme.ink, 0.035)
            border.width: root.compact ? 0 : 1
            border.color: Theme.line
        }
        // What is mono: from the lowest frequency up to the handle.
        Rectangle {
            visible: util.lows > 0
            width: util.lowsX * lowsAxis.width
            height: lowsAxis.height
            radius: Theme.radiusSmall
            color: Qt.alpha(root.editor.openBypassed ? Theme.faint : root.tint, 0.3)
            Accessible.ignored: true
        }

        Grip {
            objectName: "utilityLowsHandle"
            bounded: root.compact
            lit: root.litHandle === 5
            onTouchedChanged: root.point(5, touched)
            kept: root.compact
            handles: util
            tint: root.tint
            which: UtilityEditor.Lows
            area: lowsAxis
            at: Qt.point(util.lowsX, 0.5)
            name: qsTr("Lows in mono below")
            valueText: util.lows > 0 ? root.editor.formatValue(5, util.lows) : qsTr("off")
        }
    }
    AxisMarks {
        visible: !root.compact
        x: lowsAxis.x
        y: lowsAxis.y + lowsAxis.height + 1
        width: lowsAxis.width
        marks: [20, 50, 100, 200, 500].map(
                   hz => ({ "share": util.lowsShare(hz), "text": String(hz) }))
    }
    Text {
        visible: !root.compact
        x: lowsAxis.x
        y: lowsAxis.y - height - 2
        text: util.lows > 0 ? qsTr("Lows mono below %1").arg(root.editor.formatValue(5, util.lows))
                            : qsTr("Lows mono below: off")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    // ---- What else it does, at a glance --------------------------------------------
    Column {
        id: chips

        objectName: "utilityChips"
        visible: !root.compact
        x: image.x + image.width + 24
        y: 8
        width: Math.max(0, root.width - x - 12)
        spacing: 6

        Repeater {
            model: root.compact ? [] : [
                { "name": qsTr("Gain %1").arg(root.editor.formatValue(0, util.gain)),
                  "on": util.gain !== 0 },
                { "name": qsTr("Swap"), "on": util.swap },
                { "name": qsTr("Phase inverted"), "on": util.phase },
                { "name": qsTr("Mono"), "on": util.mono }
            ]

            delegate: Rectangle {
                required property var modelData

                width: Math.min(chips.width, chipText.implicitWidth + 20)
                height: chipText.implicitHeight + 8
                radius: height / 2
                color: modelData.on ? Qt.alpha(root.tint, 0.2) : "transparent"
                border.width: 1
                border.color: modelData.on ? root.tint : Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: modelData.on ? qsTr("%1, on").arg(modelData.name)
                                              : qsTr("%1, off").arg(modelData.name)

                Text {
                    id: chipText

                    anchors.centerIn: parent
                    width: Math.min(implicitWidth, parent.width - 12)
                    elide: Text.ElideRight
                    text: parent.modelData.name
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: parent.modelData.on ? Theme.ink : Theme.inkSoft
                    Accessible.ignored: true
                }
            }
        }
    }
}
