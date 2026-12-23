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

    readonly property int levelRoom: 28
    readonly property int captionRoom: 18
    readonly property real plotHeight: Math.max(0, height - 4 - captionRoom - 8)
    /// The point before the open shaper: whose frames the followers are run on.
    readonly property string beforePoint: root.editor.openId > 0
        ? root.editor.meterPoint(root.chainPoint, "before") : ""
    readonly property color attackColour: Theme.accent
    readonly property color sustainColour: Theme.warning

    implicitHeight: 200
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Transient shaper")

    TransientEditor {
        id: shaper

        objectName: "transientEditor"
        editor: root.editor
    }

    // ---- The followers scrolling past -------------------------------------------
    Repeater {
        model: [0, -12, -24, -36, -48]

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
        x: root.levelRoom
        y: 4
        width: Math.max(0, root.width * 0.58 - root.levelRoom)
        height: root.plotHeight
        hub: root.meters
        point: root.beforePoint
        editor: shaper
        active: root.meters !== null && shaper.active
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
        x: history.x + history.width - width - 6
        y: history.y + history.height * 0.74
        text: qsTr("Gain %1 dB").arg(history.gainNow.toFixed(1))
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    // The legend under the history.
    Row {
        x: history.x
        y: history.y + history.height + 4
        spacing: 10

        Repeater {
            model: [{ "name": qsTr("Level"), "colour": Qt.alpha(Theme.inkSoft, 0.5) },
                    { "name": qsTr("Fast"), "colour": root.tint },
                    { "name": qsTr("Slow"), "colour": Qt.alpha(Theme.inkSoft, 0.8) },
                    { "name": qsTr("Attack"), "colour": root.attackColour },
                    { "name": qsTr("Sustain"), "colour": root.sustainColour }]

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

    // ---- The response ------------------------------------------------------------------
    Repeater {
        model: [24, 12, 0, -12, -24]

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
        x: history.x + history.width + 38
        y: 4
        height: Math.max(0, root.plotHeight - 12)
        width: Math.max(0, Math.min(height * 1.3, root.width - x - 14))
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

                objectName: isAttack ? "transientAttack" : "transientSustain"
                visible: shaper.active
                enabled: shaper.active
                x: shareX * response.width - width / 2
                y: shareY * response.height - height / 2
                width: 16
                height: 16
                radius: 8
                z: 2
                color: grip.pressed ? root.tint : Theme.surface
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : root.tint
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
                    color: grip.pressed ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its value beside it while it is held or pointed at.
                Rectangle {
                    visible: grip.pressed || grip.containsMouse || handle.activeFocus
                    x: handle.isAttack ? -width - 4 : handle.width + 4
                    y: -height / 2 + handle.height / 2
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
                    case Qt.Key_Escape:
                        shaper.cancel(handle.modelData.handle);
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }
    }

    // Which side of the response is which.
    Text {
        x: response.x + 4
        y: response.y + response.height - height - 3
        text: qsTr("Sustain")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: root.sustainColour
        Accessible.ignored: true
    }
    Text {
        x: response.x + response.width - width - 4
        y: response.y + response.height - height - 3
        text: qsTr("Attack")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: root.attackColour
        Accessible.ignored: true
    }

    // The values, in words.
    Text {
        objectName: "transientCaption"
        x: response.x
        y: response.y + response.height + 6
        width: Math.max(0, root.width - x - 8)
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
