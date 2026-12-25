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
    /// The drawing alone, for a small place: no numbers round it, no legend.
    property bool compact: false
    /// The parameter whose handle the host lights, -1 for none.
    property int litHandle: -1
    /// The parameter of the handle under the pointer or held, -1 for none.
    readonly property int touchedPlace: pointed
    property int pointed: -1
    /// Not used: a delay's view has no live level, but every view takes the
    /// window's meters and the chain's point alike.
    property MeterHub meters: null
    property string chainPoint

    readonly property int levelRoom: compact ? 0 : 34
    readonly property int headRoom: compact ? 0 : 24
    readonly property int footRoom: 18
    /// Compact: the beats under the drawing, where it is tall enough.
    readonly property int stripRoom: compact && height > 90 && enabled ? 16 : 0
    readonly property real plotHeight: Math.max(0, compact ? height - stripRoom
                                                          : height - headRoom - footRoom - 18)
    readonly property var handleNames: [qsTr("First repeat, time"), qsTr("Second repeat, feedback")]
    readonly property color barColour: root.editor.openBypassed ? Theme.faint : root.tint
    /// How many beats apart the beat numbers are written: few enough to read.
    readonly property int numberEvery: {
        const per = repeatsDisplay.width / Math.max(1, del.beats);
        return per >= 26 ? 1 : per >= 13 ? 2 : per >= 6.5 ? 4 : 8;
    }

    function decibelText(value) {
        return isFinite(value) ? value.toLocaleString(Qt.locale(), "f", 1) + " dB" : qsTr("silent");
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
    Accessible.name: qsTr("Delay")

    DelayEditor {
        id: del

        objectName: "delayEditor"
        editor: root.editor
    }
    HeldDrag {
        held: del.held
        onEscaped: del.cancel()
    }

    // ---- The repeats --------------------------------------------------------------------
    Text {
        objectName: "delayRepeatsCaption"
        visible: !root.compact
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
        model: root.compact ? [] : [0, -12, -24, -36, -48, -60]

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
            if (del.version < 0 || (root.compact && root.stripRoom === 0))
                return 0;
            return Math.ceil(del.beats / root.numberEvery);
        }

        delegate: Text {
            required property int index

            readonly property int beatNumber: index * root.numberEvery

            x: {
                const at = repeatsDisplay.x
                           + repeatsDisplay.width * beatNumber / Math.max(1, del.beats) - width / 2;
                return root.compact ? root.within(at, 0, root.width - width) : at;
            }
            y: repeatsDisplay.y + repeatsDisplay.height + 1
            text: String(beatNumber)
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    Rectangle {
        visible: !root.compact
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
        width: Math.max(0, root.width - x - (root.compact ? 0 : 14))
        height: Math.max(0, root.plotHeight)
        editor: del
        grid: Qt.alpha(Theme.line, root.enabled ? 1 : 0.35)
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

            delegate: PlotHandle {
                id: grab

                required property int index
                readonly property int place: {
                    if (del.version < 0)
                        return -1;
                    return del.parameterOf(index);
                }

                objectName: "delayHandle" + index
                area: repeatsDisplay
                at: {
                    if (del.version < 0)
                        return Qt.point(0, 0);
                    return Qt.point(del.xOf(index), del.yOf(index));
                }
                kept: root.compact
                halfPast: true
                shown: del.active
                lit: root.litHandle === place
                tint: root.tint
                radius: index === 0 ? 3 : 8
                letter: index === 0 ? qsTr("T") : qsTr("F")
                valueText: {
                    if (del.version < 0)
                        return "";
                    return del.textOf(index);
                }
                bubbleText: index === 0 ? qsTr("Time %1").arg(valueText)
                                        : qsTr("Feedback %1").arg(valueText)
                cursor: index === 0 ? Qt.SizeHorCursor : Qt.SizeVerCursor
                bubbleKept: root.compact
                onTouchedChanged: root.point(place, touched)
                onGrabbed: del.grab(index)
                onMoved: (across, down, byX, byY) => del.move(index === 0 ? byX / repeatsDisplay.width
                                                                          : byY / repeatsDisplay.height)
                onReleased: del.release()
                onCancelled: del.cancel()
                onNudged: (across, up, fine) => del.nudge(index, across + up, fine)
                Accessible.name: qsTr("%1, %2").arg(root.handleNames[index]).arg(valueText)
                Accessible.description: index === 0
                    ? qsTr("Drag it along the beats, or use the arrows or the wheel: right is a longer time")
                    : qsTr("Drag it up or down, or use the arrows or the wheel: up raises the feedback")
            }
        }
    }

    // The values in words, and what the bars are not.
    Text {
        objectName: "delayCaption"
        visible: !root.compact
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
