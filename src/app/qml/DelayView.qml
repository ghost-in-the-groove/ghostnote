// SPDX-License-Identifier: AGPL-3.0-or-later
// A delay's own view (ADR-0446): the repeats of a single sound as bars at
// their times, as tall as their levels on the one decibel scale, over the
// beats and the sixteenths of the tempo where the caret is. A tick on a bar
// is what the delay's cuts leave of the highs (or of the lows) in that repeat;
// in ping-pong the repeats go between the sides. Two handles: the first
// repeat, whose time is dragged (to a note value when the time follows the
// tempo), and the second, whose height is the feedback. They are dragged as the
// knobs are (heard at once, one undo step when let go, Escape gives back);
// from the keyboard Tab reaches each and the arrows and the wheel move it.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The track's hue, or the accent on a bus.
    property color tint: Theme.accent
    /// Not used: a delay's view has no live level, but every view takes the
    /// window's meters and the chain's point alike.
    property MeterHub meters: null
    property string chainPoint

    readonly property int levelRoom: 34
    readonly property int headRoom: 24
    readonly property int footRoom: 18
    readonly property real plotHeight: Math.max(0, height - headRoom - footRoom - 18)
    readonly property var handleNames: [qsTr("First repeat, time"), qsTr("Second repeat, feedback")]
    readonly property color barColour: root.editor.openBypassed ? Theme.faint : root.tint
    /// How many beats apart the beat numbers are written: few enough to read.
    readonly property int numberEvery: {
        const per = repeatsDisplay.width / Math.max(1, del.beats);
        return per >= 26 ? 1 : per >= 13 ? 2 : per >= 6.5 ? 4 : 8;
    }

    function decibelText(value) {
        return isFinite(value) ? value.toFixed(1) + " dB" : qsTr("silent");
    }

    implicitHeight: 200
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Delay")

    DelayEditor {
        id: del

        objectName: "delayEditor"
        editor: root.editor
    }

    // ---- The repeats --------------------------------------------------------------------
    Text {
        objectName: "delayRepeatsCaption"
        x: repeatsDisplay.x
        y: 2
        height: root.headRoom - 4
        width: repeatsDisplay.width
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        text: {
            // Compiled, a value a binding only reads is no dependency of it: each
            // binding here uses the one it runs again for.
            if (del.version < 0)
                return "";
            const tempo = Math.round(60 / del.beat);
            return del.pingPong
                ? qsTr("Repeats of a sound, over the beats at %1 a minute: from the left, then the right").arg(tempo)
                : qsTr("Repeats of a sound, over the beats at %1 a minute").arg(tempo);
        }
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    Repeater {
        model: [0, -12, -24, -36, -48, -60]

        delegate: Text {
            required property var modelData

            x: repeatsDisplay.x - width - 4
            y: repeatsDisplay.y + del.yOfDecibels(modelData) * repeatsDisplay.height - height / 2
            horizontalAlignment: Text.AlignRight
            text: String(modelData)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    // The beats' numbers under the display.
    Repeater {
        model: {
            if (del.version < 0)
                return 0;
            return Math.ceil(del.beats / root.numberEvery);
        }

        delegate: Text {
            required property int index

            readonly property int beatNumber: index * root.numberEvery

            x: repeatsDisplay.x + repeatsDisplay.width * beatNumber / Math.max(1, del.beats) - width / 2
            y: repeatsDisplay.y + repeatsDisplay.height + 1
            text: String(beatNumber)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Rectangle {
        x: repeatsDisplay.x
        y: repeatsDisplay.y
        width: repeatsDisplay.width
        height: repeatsDisplay.height
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.ink, 0.035)
        border.width: 1
        border.color: Theme.line
    }

    DelayRepeats {
        id: repeatsDisplay

        objectName: "delayRepeats"
        x: root.levelRoom
        y: root.headRoom
        width: Math.max(0, root.width - x - 14)
        height: Math.max(0, root.plotHeight)
        editor: del
        grid: Theme.line
        bar: Qt.alpha(root.barColour, 0.9)
        rightBar: Qt.alpha(root.barColour, 0.45)
        tick: Theme.ink
        Accessible.role: Accessible.Chart
        Accessible.name: qsTr("Delay repeats")
        Accessible.description: {
            if (del.version < 0)
                return "";
            const parts = [];
            for (let n = 1; n <= Math.min(del.repeatCount, 4); ++n)
                parts.push(qsTr("repeat %1 at %2 ms, %3").arg(n).arg(Math.round(del.timeOf(n) * 1000))
                           .arg(root.decibelText(del.levelOf(n))));
            return qsTr("Time across, level up: %1").arg(parts.join("; "));
        }

        Repeater {
            model: 2

            delegate: Rectangle {
                id: grab

                required property int index
                readonly property string valueText: {
                    if (del.version < 0)
                        return "";
                    return del.textOf(index);
                }
                readonly property real shareX: {
                    if (del.version < 0)
                        return 0;
                    return del.xOf(index);
                }
                readonly property real shareY: {
                    if (del.version < 0)
                        return 0;
                    return del.yOf(index);
                }

                objectName: "delayHandle" + index
                visible: del.active
                enabled: del.active
                x: shareX * repeatsDisplay.width - width / 2
                y: Math.max(-height / 2, Math.min(repeatsDisplay.height - height / 2,
                                                  shareY * repeatsDisplay.height - height / 2))
                width: 16
                height: 16
                radius: index === 0 ? 3 : 8
                z: 2
                color: area.pressed ? root.tint : Theme.surface
                border.width: activeFocus ? 2 : 1.5
                border.color: activeFocus ? Theme.accentInk : root.tint
                activeFocusOnTab: del.active
                Accessible.role: Accessible.Slider
                Accessible.name: qsTr("%1, %2").arg(root.handleNames[index]).arg(valueText)
                Accessible.description: index === 0
                    ? qsTr("Drag it along the beats, or use the arrows or the wheel: right is a longer time")
                    : qsTr("Drag it up or down, or use the arrows or the wheel: up raises the feedback")

                Text {
                    anchors.centerIn: parent
                    text: grab.index === 0 ? qsTr("T") : qsTr("F")
                    textFormat: Text.PlainText
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    color: area.pressed ? Theme.accentText : root.tint
                    Accessible.ignored: true
                }

                // Its value beside it while it is held or pointed at.
                Rectangle {
                    visible: area.pressed || area.containsMouse || grab.activeFocus
                    x: grab.x + grab.width + width + 4 > repeatsDisplay.width ? -width - 4 : grab.width + 4
                    y: grab.y < height ? grab.height : -height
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
                        text: grab.index === 0 ? qsTr("Time %1").arg(grab.valueText)
                                               : qsTr("Feedback %1").arg(grab.valueText)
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
                    cursorShape: grab.index === 0 ? Qt.SizeHorCursor : Qt.SizeVerCursor
                    onPressed: mouse => {
                        grab.forceActiveFocus();
                        del.grab(grab.index);
                        const at = mapToItem(repeatsDisplay, mouse.x, mouse.y);
                        start = grab.index === 0 ? at.x : at.y;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = mapToItem(repeatsDisplay, mouse.x, mouse.y);
                        del.move(grab.index === 0 ? (at.x - start) / repeatsDisplay.width
                                                  : (at.y - start) / repeatsDisplay.height);
                    }
                    onReleased: del.release()
                    onCanceled: del.cancel()
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        del.nudge(grab.index, event.angleDelta.y / 120,
                                  (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0);
                        event.accepted = true;
                    }
                }

                Keys.onPressed: event => {
                    const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
                    switch (event.key) {
                    case Qt.Key_Escape:
                        // A drag given back; with none, the key is not ours.
                        if (!del.held)
                            return;
                        del.cancel();
                        break;
                    case Qt.Key_Left:
                    case Qt.Key_Down:
                        del.nudge(grab.index, -1, fine);
                        break;
                    case Qt.Key_Right:
                    case Qt.Key_Up:
                        del.nudge(grab.index, 1, fine);
                        break;
                    default:
                        return;
                    }
                    event.accepted = true;
                }
            }
        }
    }

    // The values in words, and what the bars are not.
    Text {
        objectName: "delayCaption"
        x: repeatsDisplay.x
        y: repeatsDisplay.y + repeatsDisplay.height + 14
        width: Math.max(0, root.width - x - 8)
        elide: Text.ElideRight
        text: {
            if (del.version < 0)
                return "";
            let line = qsTr("Every %1 ms   Feedback %2")
                           .arg(Math.round(del.seconds * 1000))
                           .arg(del.textOf(1));
            if (del.highCut || del.lowCut)
                line += "   " + qsTr("Ticks: what the cuts leave of the highs (8 kHz) and the lows (100 Hz)");
            if (del.coloured)
                line += "   " + qsTr("The bars are the loop's gain and cuts: the character, wow, glide and duck are not on them");
            return line;
        }
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
}
