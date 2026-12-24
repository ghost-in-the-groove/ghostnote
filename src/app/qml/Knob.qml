// SPDX-License-Identifier: AGPL-3.0-or-later
// One knob of an effect's view (ADR-0413): dragged up and down, the wheel and
// the arrows turn it, Shift for the fine step; a double click (or Return)
// types a value as the units are written ("-6 dB", "2k", "A4", "1/8.").
// Turning it is heard at once without an undo step (the editor's preview);
// letting go, or a pause in the wheel or the keys, is one "Change effect".
// It also turns a macro of an effect's card (ADR-0417), whose parameter is the
// macro's own map: it moves several parameters from 0 to 1 at once, and a
// compact one fits four on a card. A rig's macro and its trim (ADR-0441) are
// knobs too: their map names the kind (`rigKnob`) and the slot, and the editor
// reads, hears and writes them (rigKnobText(), previewRigKnob(), ...).
//
// A knob says who moves it besides the hand (ADR-0441, section 2), from the
// `mark` of its parameter: the number of the macro that drives it and, in a thin
// arc inside the ring, the range the macro takes it through (turning it turns
// nothing; the editor says which macro); a filled dot when the snapshot shown
// holds its own value (its menu takes it back or gives it to the whole rig);
// a wave when it changes during the song; a note or "wah" when it follows the
// notes or the wah marks; and "for the whole rig" when a snapshot is shown that
// cannot hold it. Each is also in its accessible description.
//
// Views hold many of them, so it is kept light: its dial is one item that
// draws itself and takes the pointer (KnobDial), its words are plain Text
// but for the name (PlainLabel), and the field to type in is made only when a value is typed.
import QtQuick
import Ghostnote.App

FocusScope {
    id: root

    required property EffectEditor editor
    /// The parameter as the editor's openSections gives it: place, name,
    /// unit, min, max, initial, choices, steps.
    required property var parameter
    /// Its value as the song holds it.
    required property real value
    /// What the arc is drawn in: the track's hue, or the accent on a bus.
    property color tint: Theme.accent
    /// A macro's knob: its parameter's `macroPlace` and `effectId` say which.
    readonly property bool isMacro: parameter.macroPlace !== undefined && parameter.macroPlace >= 0
    /// A knob of a rig that is not a parameter of a block: its macro ("macro")
    /// or its trim ("trim"), with the `slot` of the macro.
    readonly property string rigKnob: parameter.rigKnob ?? ""
    readonly property bool isRigKnob: rigKnob.length > 0
    /// What moves it besides the hand: the knob's own `mark`, or the editor's
    /// mark of the open effect's parameter.
    readonly property var mark: parameter.mark !== undefined ? parameter.mark
                                                             : (editor.openMarks[parameter.place] ?? ({}))
    /// A macro drives it: it turns nothing.
    readonly property bool locked: (mark.macro ?? 0) > 0
    readonly property bool heldBySnapshot: mark.snapshot === true
    readonly property string markText: mark.text ?? ""
    /// The knob the editor names in what it says of it: a parameter's place,
    /// or the slot of a rig's macro.
    readonly property int which: isRigKnob ? (parameter.slot ?? 0) : place
    /// Smaller, with its name (and its value while turned) under the dial.
    property bool compact: false
    /// Its three lines close together, for a row of them of a set height.
    property bool tight: false
    property int dialSize: compact ? 32 : 44
    /// A macro under the pointer moves this parameter: it is lit.
    property bool lit: false
    /// The pointer is over the dial.
    readonly property bool hovered: dial.hovered

    readonly property int place: parameter.place ?? -1
    /// A choice: whole values, a step a notch.
    readonly property bool stepped: parameter.steps > 0
    /// The value heard: the song's, or the one being turned.
    property real shown: value
    /// A gesture is going on: a drag, the wheel or the keys.
    property bool held: false
    /// Escape ended the gesture that is still going on: the rest of a drag
    /// changes nothing.
    property bool cancelled: false
    /// Where along its travel the drag is, from 0 to 1, unrounded.
    property real reach: 0
    /// The field a value is typed in, while it is open.
    property Item field: null
    /// The size a compact knob's name is written in: the one its longest word
    /// fits in, down to the smallest that reads.
    readonly property int nameSize: !compact || longestWord.advanceWidth <= width
                                    ? Theme.fontCaption
                                    : Math.max(9, Math.floor(Theme.fontCaption * width
                                                             / longestWord.advanceWidth))
    readonly property string valueText: isRigKnob ? editor.rigKnobText(rigKnob, which, shown)
                                        : isMacro ? editor.macroText(parameter.effectId,
                                                                     parameter.macroPlace, shown)
                                                  : editor.formatValue(place, shown)
    /// The pixels of a drag that turn it from end to end; Shift ten times as
    /// many.
    readonly property real travel: 200
    readonly property real fine: 10

    /// Where `v` stands along its travel, from 0 to 1: a macro's is its own
    /// position.
    function shareOf(v: real): real {
        if (isRigKnob)
            return rigKnob === "trim" ? (v - parameter.min) / (parameter.max - parameter.min) : v;
        return isMacro ? v : editor.share(place, v);
    }
    /// The value at `share` of its travel, whole for a choice.
    function valueAtShare(share: real): real {
        const held = Math.max(0, Math.min(1, share));
        if (isRigKnob) {
            return rigKnob === "trim" ? Math.round((parameter.min + held * (parameter.max - parameter.min)) * 10) / 10
                                      : held;
        }
        if (isMacro)
            return held;
        const v = editor.valueAt(place, held);
        return stepped ? Math.round(v) : v;
    }
    /// Heard at once, kept in the song only once the gesture ends.
    function hear(v: real) {
        // A parameter a macro drives turns nothing: the editor says so when
        // the gesture ends.
        if (cancelled || v === shown || locked)
            return;
        shown = v;
        if (isRigKnob)
            editor.previewRigKnob(rigKnob, which, v);
        else if (isMacro)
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
        if (isRigKnob)
            editor.commitRigKnob(rigKnob, which, shown);
        else if (isMacro)
            editor.commitMacro(parameter.effectId, parameter.macroPlace, shown);
        else
            editor.commit(place, shown);
        shown = value;
    }
    /// Escape: the gesture is let go with nothing kept, and the knob shows
    /// the song's value again; the rest of a drag in progress changes nothing.
    function cancel() {
        if (!held)
            return;
        settle.stop();
        held = false;
        cancelled = dial.dragging;
        if (isRigKnob)
            editor.endRigKnob(rigKnob, which);
        else if (isMacro)
            editor.endMacroPreview(parameter.effectId, parameter.macroPlace);
        else
            editor.endPreview(place);
        shown = value;
    }
    function openTyping() {
        // A macro has no unit to type in.
        if (isMacro || isRigKnob || field !== null)
            return;
        // Made only now: most knobs are never typed in.
        field = Qt.createComponent("Ghostnote.App", "KnobField").createObject(root, {
            knob: root,
            y: readout.y - 4,
            x: -4,
            width: root.width + 8
        });
        field.forceActiveFocus();
        field.selectAll();
    }
    /// The field goes, kept or left; `refocus` gives the keyboard back to
    /// the knob.
    function closeTyping(refocus: bool) {
        const typed = field;
        if (typed === null)
            return;
        field = null;
        // Out of the knob first, so that the knob's focus is not the field's.
        typed.parent = null;
        typed.destroy();
        if (refocus)
            root.forceActiveFocus();
    }

    // A full knob is as wide as its name takes; a compact one keeps to the
    // row of four a card has room for.
    implicitWidth: compact ? 52 : Math.max(76, Math.ceil(label.implicitWidth))
    /// A line under the readout when what is turned is the whole rig's.
    readonly property int wholeHeight: mark.whole === true && !compact ? whole.implicitHeight : 0
    implicitHeight: compact ? dial.height + label.height + 2
                            : label.height + dial.height + readout.height + 4 + wholeHeight
    activeFocusOnTab: true
    onValueChanged: {
        if (!held)
            shown = value;
    }
    // The commands "Back to the rig's value" and "Give it to the whole rig" act
    // on the knob touched last.
    onHeldChanged: {
        if (held)
            editor.touchKnob(rigKnob, which);
    }
    onActiveFocusChanged: {
        if (activeFocus)
            editor.touchKnob(rigKnob, which);
    }
    // Taken out mid-gesture (its view closed): playback hears the song again.
    Component.onDestruction: {
        if (held) {
            if (isRigKnob)
                editor.endRigKnob(rigKnob, which);
            else if (isMacro)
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

    /// The menu of a knob that holds its own value in the snapshot shown.
    function openMenu() {
        if (!heldBySnapshot)
            return;
        menuLoader.active = true;
        menuLoader.item.popup(dial, 0, dial.height + 2);
    }

    Keys.onMenuPressed: openMenu()

    Accessible.role: Accessible.Dial
    Accessible.name: parameter.name ?? ""
    Accessible.description: markText.length > 0 ? qsTr("%1, %2").arg(valueText).arg(markText)
                                               : valueText
    Accessible.focusable: true
    Accessible.onIncreaseAction: turn(1, false)
    Accessible.onDecreaseAction: turn(-1, false)

    // While a gesture is going on: Escape lets it go without keeping it, and
    // so does an undo or a redo to a drag; what the wheel or the keys turned
    // is kept before either, so that it is what an undo takes back.
    HeldDrag {
        held: root.held
        history: root.editor
        onEscaped: root.cancel()
        onStepping: {
            if (dial.dragging)
                root.cancel();
            else
                root.keep();
        }
    }

    // A pause in the wheel or the keys keeps the value.
    Timer {
        id: settle

        interval: 400
        onTriggered: root.keep()
    }

    TextMetrics {
        id: longestWord

        font: Theme.figuresCaption
        text: root.compact ? (root.parameter.name ?? "").split(" ").reduce(
                                 (longest, word) => word.length > longest.length ? word : longest, "")
                           : ""
    }

    // Cut, it says its whole name in a tip.
    PlainLabel {
        id: label

        y: root.compact ? dial.height + 2 : 0
        width: root.width
        horizontalAlignment: Text.AlignHCenter
        // A compact knob has no line for its value: it takes the name's
        // while it is turned, pointed at or focused.
        text: root.compact && (root.held || root.hovered || root.activeFocus) ? root.valueText
                                                                              : (root.parameter.name ?? "")
        elide: Text.ElideRight
        // In a narrow column a name takes a second line, and a word too long
        // even for a compact knob's smallest size is broken rather than cut.
        wrapMode: Text.Wrap
        maximumLineCount: root.tight ? 1 : 2
        lineHeight: root.compact ? 0.85 : 1
        font: root.compact ? Theme.figures(root.nameSize) : Theme.figuresCaption
        color: root.compact && root.held ? Theme.accentInk : Theme.inkSoft
    }

    // The knob itself is the control the keyboard and screen readers reach:
    // its name, its role and the Tab key. The dial is what it shows and what
    // the pointer turns.
    KnobDial {
        id: dial

        objectName: "knobDial"
        y: root.compact ? 0 : root.tight ? Math.max(0, (root.height - height) / 2) : label.height + 2
        x: (root.width - width) / 2
        width: root.dialSize
        height: width
        thickness: root.compact || root.dialSize < 36 ? 3 : 3.5
        track: Theme.faint
        colour: root.tint
        pointer: Theme.ink
        halo: dragging || hovered || root.lit ? Theme.hover : "transparent"
        edgeWidth: root.activeFocus ? 2 : root.lit ? 1.5 : 0
        edge: root.activeFocus ? Theme.accentInk : root.tint
        // From the middle for a value that goes both ways (a macro's own
        // middle), from its least for the others.
        from: root.isRigKnob ? (root.rigKnob === "trim" ? root.shareOf(0) : 0)
              : root.isMacro ? root.parameter.origin
                             : root.parameter.min < 0 && root.parameter.max > 0
                               ? root.editor.share(root.place, 0) : 0
        // The range a macro takes the parameter through.
        rangeFrom: root.mark.from ?? 0
        rangeTo: root.mark.to ?? 0
        rangeColour: root.locked ? Theme.accentInk : "transparent"
        // Preview a valid typed value on the dial only. Keep the editor
        // and audio untouched until the field accepts it.
        to: {
            if (root.field && !root.locked) {
                const entered = root.editor.parseValue(root.place, root.field.text);
                if (isFinite(entered))
                    return root.shareOf(entered);
            }
            return root.shareOf(root.shown);
        }

        onDraggingChanged: {
            root.cancelled = false;
            if (dragging) {
                settle.stop();
                root.held = true;
                root.reach = root.shareOf(root.shown);
            } else {
                root.keep();
            }
        }
        onDragged: (rise, fine) => {
            root.reach = Math.max(0, Math.min(1, root.reach + rise / (root.travel * (fine ? root.fine : 1))));
            root.hear(root.valueAtShare(root.reach));
        }
        onWheeled: (notches, fine) => root.turn(notches, fine)
        onDoubleClicked: root.openTyping()
    }

    Text {
        id: readout

        objectName: "knobValue"
        y: root.tight ? root.height - height : dial.y + dial.height + 2
        width: root.width
        horizontalAlignment: Text.AlignHCenter
        visible: !root.compact && root.field === null
        text: root.compact ? "" : root.valueText
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font: Theme.figuresSmall
        color: root.held ? Theme.accentInk : Theme.ink
    }

    // What moves it besides the hand, at the dial's top right: the macro that
    // drives it, a snapshot's own value, a lane, the notes or the wah marks.
    Row {
        id: marks

        objectName: "knobMarks"
        visible: root.mark.macro > 0 || root.heldBySnapshot || root.mark.lane === true
                 || (root.mark.follows ?? "").length > 0
        x: dial.x + dial.width - width + 4
        y: dial.y - 2
        spacing: 2
        Accessible.ignored: true

        Rectangle {
            objectName: "knobMarkMacro"
            visible: root.locked
            width: 12
            height: 12
            radius: 6
            color: Theme.accentInk
            Text {
                anchors.centerIn: parent
                text: root.mark.macro ?? ""
                textFormat: Text.PlainText
                font.pixelSize: 9
                font.weight: Font.Bold
                color: Theme.surface
            }
        }
        Rectangle {
            objectName: "knobMarkSnapshot"
            visible: root.heldBySnapshot
            y: 2
            width: 8
            height: 8
            radius: 4
            color: Theme.accentInk
        }
        Text {
            objectName: "knobMarkLane"
            visible: root.mark.lane === true
            text: "\u223F"
            textFormat: Text.PlainText
            font.pixelSize: 12
            color: Theme.inkSoft
        }
        Text {
            objectName: "knobMarkFollows"
            visible: (root.mark.follows ?? "").length > 0
            text: root.mark.follows === "notes" ? "\u266A" : root.mark.follows === "wah" ? "wah" : "bar"
            textFormat: Text.PlainText
            font.pixelSize: root.mark.follows === "notes" ? 12 : 9
            color: Theme.inkSoft
        }
    }

    // A snapshot cannot hold it: what is turned is the whole rig's.
    Text {
        id: whole

        objectName: "knobWhole"
        visible: root.wholeHeight > 0
        y: readout.y + readout.height
        width: root.width
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        text: qsTr("for the whole rig")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.openMenu()
    }

    // Made the first time it opens.
    Loader {
        id: menuLoader

        active: false
        sourceComponent: AppMenu {
            objectName: "knobMenu"
            previewTitle: root.parameter.name ?? ""
            previewDetail: root.valueText
            previewIcon: Icons.tuning

            AppMenuItem {
                objectName: "knobBack"
                command: "rig.snapshotBack"
                previewTitle: root.parameter.name ?? ""
                previewDetail: qsTr("Back to the rig's value")
                text: qsTr("Back to the rig's value")
                onTriggered: root.editor.takeBack(root.rigKnob, root.which)
            }
            AppMenuItem {
                objectName: "knobGive"
                command: "rig.snapshotGive"
                previewTitle: (root.parameter.name ?? "") + " · " + root.valueText
                previewDetail: qsTr("for the whole rig")
                text: qsTr("Give it to the whole rig")
                // A macro's value has no door to the rig.
                enabled: !root.isRigKnob
                disabledReason: qsTr("A macro's value stays in the snapshot.")
                onTriggered: root.editor.giveToRig(root.rigKnob, root.which)
            }
        }
    }
}
