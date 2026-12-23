// SPDX-License-Identifier: AGPL-3.0-or-later
// What a note one clicked offers where it is (ADR-0476): a bar with the
// techniques used most, under its system, and handles on its symbols to drag
// them. It lies over the page with the caret, sized in its staff spaces.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property NoteHandles note
    required property ScoreDocument document
    required property CaretEditor editor
    /// Pixels in a staff space.
    required property real unit
    /// Where the note is, and the ink of its system, in staff spaces.
    required property rect place
    required property rect system
    /// The part of this item in view, in pixels.
    required property rect shown
    /// The colour of the page under it.
    required property color paper
    /// Whether a handle is being dragged.
    readonly property bool dragging: held !== null
    property Item held: null

    /// Asks for the menu of the note's symbols.
    signal menuRequested
    /// A handle was clicked and not dragged: the click is for what lies under
    /// it, at `at` in staff spaces.
    signal clickedThrough(at: point, modifiers: int)

    /// Lets go of a handle without changing anything.
    function cancel() {
        held = null;
    }

    // A technique drawn as a line icon, lit while the note has it.
    component Technique: IconButton {
        /// The effect as core::NoteEffect numbers it.
        required property int effect

        objectName: "noteTechnique-" + effect
        checked: (root.editor.caretEffects & (1 << effect)) !== 0
        tip: root.editor.effectName(effect)
        keys: root.editor.effectKey(effect)
        Accessible.role: Accessible.CheckBox
        Accessible.checked: checked
        onClicked: root.editor.toggleEffect(effect)
    }
    // One lettered as the score letters it.
    component Lettered: Chip {
        required property int effect

        objectName: "noteTechnique-" + effect
        implicitHeight: Theme.tool
        sidePadding: 6
        fontSize: Theme.fontSmall
        on: (root.editor.caretEffects & (1 << effect)) !== 0
        tip: KeyMap.tip(root.editor.effectName(effect), root.editor.effectKey(effect))
        Accessible.name: root.editor.effectName(effect)
        onClicked: root.editor.toggleEffect(effect)
    }

    // The keyboard does all of it from the score: the effects' own keys, and
    // the menu key for the forms of a symbol (ADR-0235).
    Repeater {
        model: root.note.handles.length

        delegate: MouseArea {
            id: handle

            required property int index
            readonly property var info: root.note.handles[index] ?? ({ kind: "", x: 0, y: 0 })
            readonly property bool sideways: info.kind === "palm-mute"
            readonly property bool dragged: root.held === handle
            // Where it is dragged to, along the way it goes.
            property point at: Qt.point(info.x, info.y)
            property point grab
            property var told: ({})
            // Whether it has left the place it was pressed at.
            property bool moved: false

            function follow(x: real, y: real) {
                const px = (handle.x + x) / root.unit - grab.x;
                const py = (handle.y + y) / root.unit - grab.y;
                at = sideways ? Qt.point(px, info.y) : Qt.point(info.x, py);
                told = root.note.drag(index, at, false);
            }

            objectName: "noteHandle-" + info.kind
            Accessible.ignored: true
            width: 24
            height: 24
            x: info.x * root.unit - width / 2
            y: info.y * root.unit - height / 2
            hoverEnabled: true
            preventStealing: true
            cursorShape: sideways ? Qt.SizeHorCursor : Qt.SizeVerCursor

            onPressed: mouse => {
                grab = Qt.point((mouse.x - width / 2) / root.unit, (mouse.y - height / 2) / root.unit);
                at = Qt.point(info.x, info.y);
                told = ({});
                moved = false;
                root.held = handle;
            }
            onPositionChanged: mouse => {
                if (!dragged)
                    return;
                // A hand that shakes as it clicks drags nothing.
                moved = moved || Math.hypot(mouse.x - width / 2 - grab.x * root.unit,
                                            mouse.y - height / 2 - grab.y * root.unit) >= 4;
                if (moved)
                    follow(mouse.x, mouse.y);
            }
            onReleased: mouse => {
                const clicked = dragged && !moved;
                const dropped = dragged && moved && told.label !== undefined;
                const under = Qt.point((x + mouse.x) / root.unit, (y + mouse.y) / root.unit);
                root.held = null;
                if (dropped)
                    root.note.drag(index, at, true);
                else if (clicked) {
                    // The note under it lets go of this one, and of its handles.
                    const modifiers = mouse.modifiers;
                    Qt.callLater(() => root.clickedThrough(under, modifiers));
                }
            }
            onCanceled: root.held = null

            // From where it was to where it goes.
            Rectangle {
                visible: handle.dragged
                x: handle.width / 2 + (handle.sideways ? Math.min(0, handle.at.x - handle.info.x) * root.unit : -1)
                y: handle.height / 2 + (handle.sideways ? -1 : Math.min(0, handle.at.y - handle.info.y) * root.unit)
                width: handle.sideways ? Math.abs(handle.at.x - handle.info.x) * root.unit : 2
                height: handle.sideways ? 2 : Math.abs(handle.at.y - handle.info.y) * root.unit
                color: Qt.alpha(Theme.pageAccentInk, 0.5)
            }
            Rectangle {
                readonly property real size: handle.dragged || handle.containsMouse ? 13 : 10

                x: handle.width / 2 - size / 2 + (handle.dragged ? (handle.at.x - handle.info.x) * root.unit : 0)
                y: handle.height / 2 - size / 2 + (handle.dragged ? (handle.at.y - handle.info.y) * root.unit : 0)
                width: size
                height: size
                radius: size / 2
                color: handle.dragged || handle.containsMouse ? Theme.pageAccent : root.paper
                border.width: 2
                border.color: Theme.pageAccentInk

                ToolTip.visible: handle.dragged ? handle.told.label !== undefined : handle.containsMouse
                ToolTip.delay: handle.dragged ? 0 : Theme.tipDelay
                ToolTip.text: handle.dragged ? handle.told.label ?? ""
                              : handle.sideways ? qsTr("Drag to the sides: how many notes it covers")
                              : handle.info.kind === "bend" ? qsTr("Drag up or down: how far it bends")
                                                            : qsTr("Drag up or down: how wide it is")
            }
        }
    }

    Rectangle {
        id: bar

        readonly property bool under: (root.system.y + root.system.height) * root.unit + 8 + height
                                      <= root.shown.y + root.shown.height

        objectName: "noteTechniques"
        visible: !root.dragging
        width: tools.implicitWidth + 8
        height: tools.implicitHeight + 8
        x: Math.max(root.shown.x + 4, Math.min(root.shown.x + root.shown.width - width - 4,
                                               (root.place.x + root.place.width / 2) * root.unit - width / 2))
        // Over the system when there is no room left under it.
        y: under ? (root.system.y + root.system.height) * root.unit + 8
                 : Math.max(root.shown.y + 4, root.system.y * root.unit - height - 8)
        radius: Theme.radiusSmall
        color: Theme.surface
        border.width: 1
        border.color: Theme.line
        Accessible.role: Accessible.ToolBar
        Accessible.name: qsTr("Techniques of the note")

        // Clicks beside the buttons are not for the page under it.
        MouseArea {
            anchors.fill: parent
            Accessible.ignored: true
        }

        Row {
            id: tools

            anchors.centerIn: parent
            spacing: 2

            Lettered { effect: 5; text: "P.M." }
            Technique { effect: 7; iconPath: Icons.letRing }
            // None, then a vibrato, then a wide one.
            IconButton {
                objectName: "noteTechnique-4"
                checked: root.editor.caretVibrato > 0
                iconPath: root.editor.caretVibrato === 2 ? Icons.vibratoWide : Icons.vibrato
                tip: root.editor.caretVibrato === 2 ? qsTr("Wide vibrato") : root.editor.effectName(4)
                keys: root.editor.effectKey(4)
                Accessible.role: Accessible.CheckBox
                Accessible.checked: checked
                onClicked: root.editor.setVibrato((root.editor.caretVibrato + 1) % 3)
            }
            Technique { effect: 3; iconPath: Icons.bend }
            Lettered { effect: 1; text: "H/P" }
            Technique { effect: 2; iconPath: Icons.slide }
            Technique { effect: 6; iconPath: Icons.deadNote }
            IconButton {
                objectName: "noteTechniqueMore"
                enabled: root.note.marked
                iconPath: Icons.more
                tip: qsTr("Its symbols: form, drawing and colour")
                onClicked: root.menuRequested()
            }
        }
    }
}
