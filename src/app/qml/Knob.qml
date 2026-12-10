// SPDX-License-Identifier: AGPL-3.0-or-later
// One knob of an effect's view (ADR-0413): dragged up and down, the wheel and
// the arrows turn it, Shift for the fine step; a double click (or Return)
// types a value as the units are written ("-6 dB", "2k", "A4", "1/8.").
// Turning it is heard at once without an undo step (the editor's preview);
// letting go, or a pause in the wheel or the keys, is one "Change effect".
// It also turns a macro of an effect's card (ADR-0417), whose parameter is the
// macro's own map: it moves several parameters from 0 to 1 at once, and a
// compact one fits four on a card.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

FocusScope {
    id: root

    required property EffectChainEditor editor
    /// The parameter as the editor's openSections gives it: place, name,
    /// unit, min, max, initial, choices, steps.
    required property var parameter
    /// Its value as the song holds it.
    required property real value
    /// What the arc is drawn in: the track's hue, or the accent on a bus.
    property color tint: Theme.accent
    /// A macro's knob: its parameter's `macroPlace` and `effectId` say which.
    readonly property bool isMacro: parameter.macroPlace !== undefined && parameter.macroPlace >= 0
    /// Smaller, with its name (and its value while turned) under the dial.
    property bool compact: false
    /// A macro under the pointer moves this parameter: it is lit.
    property bool lit: false
    /// The pointer is over the dial.
    readonly property bool hovered: hover.hovered

    readonly property int place: parameter.place
    /// A choice: whole values, a step a notch.
    readonly property bool stepped: parameter.steps > 0
    /// The value heard: the song's, or the one being turned.
    property real shown: value
    /// A gesture is going on: a drag, the wheel or the keys.
    property bool held: false
    /// Where along its travel the drag is, from 0 to 1, unrounded.
    property real reach: 0
    property real lastY: 0
    readonly property string valueText: isMacro ? editor.macroText(parameter.effectId,
                                                                   parameter.macroPlace, shown)
                                                : editor.formatValue(place, shown)
    /// The pixels of a drag that turn it from end to end; Shift ten times as
    /// many.
    readonly property real travel: 200
    readonly property real fine: 10

    /// Where `v` stands along its travel, from 0 to 1: a macro's is its own
    /// position.
    function shareOf(v: real): real {
        return isMacro ? v : editor.share(place, v);
    }
    /// The value at `share` of its travel, whole for a choice.
    function valueAtShare(share: real): real {
        const held = Math.max(0, Math.min(1, share));
        if (isMacro)
            return held;
        const v = editor.valueAt(place, held);
        return stepped ? Math.round(v) : v;
    }
    /// Heard at once, kept in the song only once the gesture ends.
    function hear(v: real) {
        if (v === shown)
            return;
        shown = v;
        if (isMacro)
            editor.previewMacro(parameter.effectId, parameter.macroPlace, v);
        else
            editor.preview(place, v);
    }
    /// Turns it by `notches` steps: a hundredth of its travel each (a
    /// thousandth with Shift), or one choice. Kept after a pause.
    function turn(notches: real, fineStep: bool) {
        held = true;
        if (stepped) {
            hear(Math.max(parameter.min, Math.min(parameter.max, Math.round(shown + notches))));
        } else {
            const step = fineStep ? 0.001 : 0.01;
            hear(valueAtShare(shareOf(shown) + notches * step));
        }
        settle.restart();
    }
    /// Straight to `v`, kept at once.
    function setTo(v: real) {
        held = true;
        hear(v);
        keep();
    }
    /// The gesture is over: one "Change effect", nothing when it ends where
    /// it began.
    function keep() {
        settle.stop();
        if (!held)
            return;
        held = false;
        if (isMacro)
            editor.commitMacro(parameter.effectId, parameter.macroPlace, shown);
        else
            editor.commit(place, shown);
        shown = value;
    }
    function openTyping() {
        // A macro has no unit to type in.
        if (isMacro)
            return;
        typing.active = true;
        typing.item.forceActiveFocus();
        typing.item.selectAll();
    }

    implicitWidth: compact ? 52 : 76
    implicitHeight: compact ? dial.height + label.height + 2
                            : label.height + dial.height + readout.height + 4
    activeFocusOnTab: true
    onValueChanged: {
        if (!held)
            shown = value;
    }
    // Taken out mid-gesture (its view closed): playback hears the song again.
    Component.onDestruction: {
        if (held) {
            if (isMacro)
                editor.endMacroPreview(parameter.effectId, parameter.macroPlace);
            else
                editor.endPreview(place);
        }
    }

    Keys.onPressed: event => {
        const fineStep = (event.modifiers & Qt.ShiftModifier) !== 0;
        switch (event.key) {
        case Qt.Key_Up:
        case Qt.Key_Right:
            turn(1, fineStep);
            break;
        case Qt.Key_Down:
        case Qt.Key_Left:
            turn(-1, fineStep);
            break;
        case Qt.Key_PageUp:
            turn(stepped ? 1 : 10, false);
            break;
        case Qt.Key_PageDown:
            turn(stepped ? -1 : -10, false);
            break;
        case Qt.Key_Home:
            setTo(parameter.min);
            break;
        case Qt.Key_End:
            setTo(parameter.max);
            break;
        case Qt.Key_Delete:
        case Qt.Key_Backspace:
            setTo(parameter.initial);
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_F2:
            openTyping();
            break;
        default:
            return;
        }
        event.accepted = true;
    }

    Accessible.role: Accessible.Dial
    Accessible.name: parameter.name
    Accessible.description: valueText
    Accessible.focusable: true
    Accessible.onIncreaseAction: turn(1, false)
    Accessible.onDecreaseAction: turn(-1, false)

    // A pause in the wheel or the keys keeps the value.
    Timer {
        id: settle

        interval: 400
        onTriggered: root.keep()
    }

    PlainLabel {
        id: label

        y: root.compact ? dial.height + 2 : 0
        width: root.width
        horizontalAlignment: Text.AlignHCenter
        // A compact knob has no line for its value: it takes the name's
        // while it is turned, pointed at or focused.
        text: root.compact && (root.held || root.hovered || root.activeFocus) ? root.valueText
                                                                              : root.parameter.name
        elide: Text.ElideRight
        font.pixelSize: Theme.fontCaption
        font.features: {
            "tnum": 1
        }
        color: root.compact && root.held ? Theme.accentInk : Theme.inkSoft
    }

    Item {
        id: dial

        objectName: "knobDial"
        // The knob itself is the control the keyboard and screen readers
        // reach: its name, its role and the Tab key.
        Accessible.ignored: true
        y: root.compact ? 0 : label.height + 2
        anchors.horizontalCenter: parent.horizontalCenter
        width: root.compact ? 32 : 44
        height: width

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: width / 2
            color: drag.active || hover.hovered || root.lit ? Theme.hover : "transparent"
            border.width: root.activeFocus ? 2 : root.lit ? 1.5 : 0
            border.color: root.activeFocus ? Theme.accentInk : root.tint
        }
        KnobArc {
            anchors.fill: parent
            thickness: root.compact ? 3 : 3.5
            track: Theme.faint
            colour: root.tint
            // From the middle for a value that goes both ways (a macro's
            // own middle), from its least for the others.
            from: root.isMacro ? root.parameter.origin
                               : root.parameter.min < 0 && root.parameter.max > 0
                                 ? root.editor.share(root.place, 0) : 0
            to: root.shareOf(root.shown)
        }
        // The pointer, at the value.
        Rectangle {
            readonly property real angle: (135 + 270 * root.shareOf(root.shown)) * Math.PI / 180

            x: dial.width / 2 + Math.cos(angle) * dial.width / 4 - width / 2
            y: dial.height / 2 + Math.sin(angle) * dial.width / 4 - height / 2
            width: 5
            height: 5
            radius: 2.5
            color: Theme.ink
        }

        HoverHandler {
            id: hover

            cursorShape: Qt.SizeVerCursor
        }
        DragHandler {
            id: drag

            target: null
            dragThreshold: 2
            onActiveChanged: {
                if (active) {
                    settle.stop();
                    root.held = true;
                    root.reach = root.shareOf(root.shown);
                    root.lastY = centroid.position.y;
                } else {
                    root.keep();
                }
            }
            onCentroidChanged: {
                if (!active)
                    return;
                const y = centroid.position.y;
                const fineStep = (centroid.modifiers & Qt.ShiftModifier) !== 0;
                root.reach = Math.max(0, Math.min(1, root.reach - (y - root.lastY)
                                                  / (root.travel * (fineStep ? root.fine : 1))));
                root.lastY = y;
                root.hear(root.valueAtShare(root.reach));
            }
        }
        TapHandler {
            onDoubleTapped: root.openTyping()
        }
        WheelHandler {
            target: null
            onWheel: event => {
                const notches = (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x) / 120;
                root.turn(notches, (event.modifiers & Qt.ShiftModifier) !== 0);
            }
        }
    }

    PlainLabel {
        id: readout

        objectName: "knobValue"
        y: dial.y + dial.height + 2
        width: root.width
        horizontalAlignment: Text.AlignHCenter
        visible: !root.compact && !typing.active
        text: root.valueText
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSmall
        font.features: {
            "tnum": 1
        }
        color: root.held ? Theme.accentInk : Theme.ink
    }

    // The value typed: made on a double click, gone once kept or left.
    Loader {
        id: typing

        y: readout.y - 4
        x: -4
        width: root.width + 8
        active: false
        sourceComponent: Field {
            id: field

            property bool wrong: false

            objectName: "knobField"
            implicitHeight: 24
            font.pixelSize: Theme.fontSmall
            horizontalAlignment: TextInput.AlignHCenter
            text: root.valueText
            color: wrong ? Theme.dangerInk : Theme.ink
            Accessible.name: qsTr("%1, type a value").arg(root.parameter.name)
            onTextEdited: wrong = false
            onAccepted: {
                const v = root.editor.parseValue(root.place, text);
                if (isNaN(v)) {
                    wrong = true;
                    return;
                }
                root.editor.commit(root.place, v);
                typing.active = false;
                root.forceActiveFocus();
            }
            onActiveFocusChanged: {
                if (!activeFocus)
                    typing.active = false;
            }
            Keys.onEscapePressed: {
                typing.active = false;
                root.forceActiveFocus();
            }
        }
    }
}
