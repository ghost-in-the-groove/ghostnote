// SPDX-License-Identifier: AGPL-3.0-or-later
// A transient shaper's own view (ADR-0449): the level coming in with the
// shaper's two followers scrolling past, the stretches where the attack and
// where the sustain act marked between them, and the gain it asks for under
// them; beside it the response, the gain for how far the fast follower stands
// over the slow one, with the live point on it. The attack and the sustain are
// handles on the response, dragged up and down as the knobs are (heard at once,
// one undo step when let go); from the keyboard Tab goes from one to the other,
// the arrows and the wheel move it, Escape gives a drag back.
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
    readonly property int captionRoom: Math.max(18, 4 + Math.ceil(legend.height), Math.ceil(caption.height) - 6)
    readonly property real plotHeight: Math.max(0, height - 4 - captionRoom - 8)
    /// The point before the open shaper: whose frames the followers are run on.
    readonly property string beforePoint: root.editor.openId > 0
        ? root.editor.meterPoint(root.chainPoint, "before") : ""
    readonly property color attackColour: Theme.accent
    readonly property color sustainColour: Theme.warning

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
    Accessible.name: qsTr("Transient shaper")

    TransientEditor {
        id: shaper

        objectName: "transientEditor"
        editor: root.editor
    }
    HeldDrag {
        held: shaper.held >= 0
        onEscaped: shaper.cancel(shaper.held)
    }

    // ---- The followers scrolling past -------------------------------------------
    Repeater {
        model: root.compact ? [] : [0, -12, -24, -36, -48]

        delegate: Text {
            required property var modelData

            x: 0
            width: root.levelRoom - 6
            y: history.y + (1 - shaper.levelShare(modelData)) * history.height
               * shaper.levelsShare - height / 2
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

    TransientHistory {
        id: history

        objectName: "transientHistory"
        visible: !root.compact
        x: root.levelRoom
        y: 4
        width: Math.max(0, root.width * 0.58 - root.levelRoom)
        height: root.plotHeight
        hub: root.meters
        point: root.beforePoint
        editor: shaper
        active: root.meters !== null && shaper.active && !root.compact
        grid: Theme.line
        peak: Qt.alpha(Theme.inkSoft, 0.16)
        fast: root.editor.openBypassed ? Theme.faint : root.tint
        slow: Qt.alpha(Theme.inkSoft, 0.8)
        attackZone: Qt.alpha(root.attackColour, 0.4)
        sustainZone: Qt.alpha(root.sustainColour, 0.4)
        gain: Qt.alpha(root.tint, 0.5)
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Level, its fast and slow followers and the gain asked for")
        Accessible.description: qsTr("The last eight seconds")
    }

    Text {
        objectName: "transientGain"
        visible: !root.compact
        x: history.x + history.width - width - 6
        y: history.y + history.height * 0.74
        text: qsTr("Gain %1 dB").arg(history.gainNow.toLocaleString(Qt.locale(), "f", 1))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    // The legend under the history, on as many lines as it takes there.
    PlotLegend {
        id: legend

        visible: !root.compact
        x: history.x
        y: history.y + history.height + 4
        width: history.width
        gap: 10
        entries: [{ "name": qsTr("Level"), "colour": Qt.alpha(Theme.inkSoft, 0.5) },
                  { "name": qsTr("Fast"), "colour": root.tint },
                  { "name": qsTr("Slow"), "colour": Qt.alpha(Theme.inkSoft, 0.8) },
                  { "name": qsTr("Attack"), "colour": root.attackColour },
                  { "name": qsTr("Sustain"), "colour": root.sustainColour }]
    }

    // ---- The response ------------------------------------------------------------------
    Repeater {
        model: root.compact ? [] : [24, 12, 0, -12, -24]

        delegate: Text {
            required property var modelData

            x: response.x - width - 4
            y: response.y + (24 - modelData) / 48 * response.height - height / 2
            horizontalAlignment: Text.AlignRight
            text: modelData > 0 ? "+" + modelData : String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    // The dead zone, where the followers are too close to move anything.
    Rectangle {
        x: response.x + shaper.deadLeft * response.width
        y: response.y
        width: (shaper.deadRight - shaper.deadLeft) * response.width
        height: response.height
        color: Qt.alpha(Theme.ink, 0.06)
        Accessible.ignored: true
    }

    Rectangle {
        visible: !root.compact
        x: response.x
        y: response.y
        width: response.width
        height: response.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
        z: -1
    }

    TransientResponse {
        id: response

        objectName: "transientResponse"
        x: root.compact ? 0 : history.x + history.width + 38
        y: root.compact ? 0 : 4
        height: Math.max(0, root.compact ? root.height : root.plotHeight - 12)
        width: Math.max(0, root.compact ? root.width : Math.min(height * 1.3, root.width - x - 14))
        hub: root.meters
        point: root.beforePoint
        editor: shaper
        active: root.meters !== null && shaper.active
        grid: Theme.line
        curve: root.editor.openBypassed ? Theme.faint : root.tint
        dot: Theme.ink
        thickness: 1.75
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Transient shaper response")
        Accessible.description: qsTr("How far the fast follower stands over the slow one across, the gain up, in dB")

        Repeater {
            model: [{ "handle": TransientEditor.Attack }, { "handle": TransientEditor.Sustain }]

            delegate: Rectangle {
                id: handle

                required property var modelData
                readonly property bool isAttack: modelData.handle === TransientEditor.Attack
                readonly property real shareX: isAttack ? shaper.attackX : shaper.sustainX
                readonly property real shareY: isAttack ? shaper.attackY : shaper.sustainY
                readonly property string valueText: root.editor.formatValue(
                    isAttack ? 0 : 1, isAttack ? shaper.attack : shaper.sustain)

                readonly property int place: isAttack ? 0 : 1
                opacity: enabled ? 1 : 0
                readonly property bool lit: root.litHandle === place
                readonly property bool touched: grip.pressed || grip.containsMouse
                onTouchedChanged: root.point(place, touched)

                objectName: isAttack ? "transientAttack" : "transientSustain"
                visible: shaper.active
                enabled: shaper.active
                x: root.compact
                   ? root.within(shareX * response.width - width / 2, 0, response.width - width)
                   : shareX * response.width - width / 2
                y: root.compact
                   ? root.within(shareY * response.height - height / 2, 0, response.height - height)
                   : shareY * response.height - height / 2
                width: 16
                height: 16
                radius: 8
                z: 2
                color: lit ? Theme.ink : grip.pressed ? root.tint : Theme.surface
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : lit ? Theme.ink : root.tint
                activeFocusOnTab: shaper.active
                Accessible.role: Accessible.Slider
                Accessible.name: isAttack ? qsTr("Attack, %1").arg(valueText)
                                          : qsTr("Sustain, %1").arg(valueText)
                Accessible.description: qsTr("Drag it up or down, or use the arrows or the wheel")

                Text {
                    anchors.centerIn: parent
                    text: handle.isAttack ? qsTr("A", "attack handle") : qsTr("S", "sustain handle")
                    textFormat: Text.PlainText
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    color: handle.lit ? Theme.surface : grip.pressed ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its value beside it while it is held or pointed at.
                Rectangle {
                    visible: grip.pressed || grip.containsMouse || handle.activeFocus
                    x: {
                        const before = -width - 4;
                        const after = handle.width + 4;
                        if (!root.compact)
                            return handle.isAttack ? before : after;
                        // The other side where its own has no room.
                        const fitsBefore = handle.x + before >= 0;
                        const fitsAfter = handle.x + after + width <= response.width;
                        const side = handle.isAttack ? (fitsBefore ? before : after)
                                                     : (fitsAfter ? after : before);
                        return root.within(side, -handle.x, response.width - handle.x - width);
                    }
                    y: {
                        const level = -height / 2 + handle.height / 2;
                        return root.compact
                               ? root.within(level, -handle.y, response.height - handle.y - height)
                               : level;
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
                        text: handle.valueText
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
                        handle.forceActiveFocus();
                        shaper.grab(handle.modelData.handle);
                        const at = mapToItem(response, mouse.x, mouse.y);
                        offset = handle.shareY * response.height - at.y;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = mapToItem(response, mouse.x, mouse.y);
                        shaper.move(handle.modelData.handle, 0, (at.y + offset) / response.height);
                    }
                    onReleased: shaper.release(handle.modelData.handle)
                    onCanceled: shaper.cancel(handle.modelData.handle)
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        shaper.nudge(handle.modelData.handle, event.angleDelta.y / 120,
                                     (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                        event.accepted = true;
                    }
                }

                Keys.onPressed: event => {
                    const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                    switch (event.key) {
                    case Qt.Key_Left:
                    case Qt.Key_Down:
                        shaper.nudge(handle.modelData.handle, -1, fine);
                        break;
                    case Qt.Key_Right:
                    case Qt.Key_Up:
                        shaper.nudge(handle.modelData.handle, 1, fine);
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }
    }

    // Which side of the response is which: on one line, or each on its own.
    Text {
        id: sustainSide

        visible: !root.compact
        x: response.x + 4
        y: response.y + response.height - height - 3
        width: Math.max(0, Math.min(implicitWidth, response.width - 8))
        elide: Text.ElideRight
        text: qsTr("Sustain")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: root.sustainColour
        Accessible.ignored: true
    }
    Text {
        visible: !root.compact
        x: response.x + response.width - width - 4
        y: sustainSide.y - (width + sustainSide.width + 16 > response.width ? height : 0)
        width: Math.max(0, Math.min(implicitWidth, response.width - 8))
        elide: Text.ElideRight
        text: qsTr("Attack")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: root.attackColour
        Accessible.ignored: true
    }

    // The values, in words.
    Text {
        id: caption

        objectName: "transientCaption"
        visible: !root.compact
        x: response.x
        y: response.y + response.height + 6
        width: Math.max(0, root.width - x - 8)
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        elide: Text.ElideRight
        text: qsTr("Attack %1   Sustain %2")
                  .arg(root.editor.formatValue(0, shaper.attack))
                  .arg(root.editor.formatValue(1, shaper.sustain))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
}
