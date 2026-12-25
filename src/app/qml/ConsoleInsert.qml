// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

// One effect in a column of the console (ADR-0484): its switch, its name and,
// along its foot, what it takes off. With little height it is its icon alone,
// and in the list of a whole chain it is a row with both.
Item {
    id: root
    required property var strip
    required property int row
    required property var effect
    /// A row of the list that shows a whole chain (showChain()).
    property bool listed: false
    readonly property var desk: strip.desk
    readonly property bool beside: !listed && strip.sideOpen
    readonly property bool icon: !listed && !beside && desk.plan.icons
    readonly property bool on: !effect.off && !strip.silenced
    /// The inspector shows it.
    readonly property bool chosen: beside ? strip.sideId === effect.effectId
                                          : strip.selected && desk.inspecting && desk.editor.openId === effect.effectId
    readonly property bool expanded: !listed && (beside ? chosen : strip.quickId === effect.effectId)
    readonly property bool reduces: ["compressor", "limiter", "multiband"].includes(effect.kind)
    /// Its quick controls, or its settings when its chain is unfolded beside.
    function toggle() {
        const id = effect.effectId;
        if (beside) {
            desk.setSideEffect(strip.channel, expanded ? 0 : id);
            if (expanded)
                strip.revealInsert(root);
        } else {
            const open = !expanded;
            desk.select(strip.channel);
            desk.editor.current = row;
            desk.openCurrent();
            desk.expanded = open ? id : 0;
            if (open)
                strip.revealInsert(root);
        }
    }
    function press() {
        if (beside)
            toggle();
        else
            desk.openInsert(strip.channel, row, root);
    }
    function takeKeyboard() {
        label.forceActiveFocus(Qt.OtherFocusReason);
    }
    /// The menu, under the insert for the keyboard and at the pointer for the
    /// mouse.
    function openMenu(under: bool) {
        actions.active = true;
        if (under)
            actions.item.popup(head, 0, head.height + 2);
        else
            actions.item.popup();
    }
    function moveBy(delta: int) {
        const to = row + delta;
        if (to < 0 || to >= strip.inserts.length)
            return;
        desk.backend.transfer(strip.channel, effect.effectId, strip.channel, delta < 0 ? to : to + 1, false);
    }
    function remove() {
        // This insert goes with its effect.
        const column = strip;
        const at = row;
        column.desk.select(column.channel);
        column.desk.editor.remove(at);
        column.focusInsert(at);
    }
    readonly property string shortName: strip.desk.briefOf(effect.kind, effect.name)
    readonly property int rowHeight: listed ? Theme.scaled(28) : beside ? Theme.scaled(27)
                                     : icon ? Theme.scaled(19) : strip.chain.row
    width: icon ? rowHeight : parent?.width ?? 0
    height: icon || listed ? rowHeight
          : rowHeight + (beside ? 0 : strip.chain.gap) + (preview.active ? preview.height + 2 : 0)
            + (quick.active ? quick.height + 2 : 0) + side.height
    Rectangle {
        id: head
        width: parent.width
        height: root.rowHeight
        radius: 3
        color: root.chosen ? Qt.tint(Theme.desk, Qt.alpha(root.strip.hue, 0.24)) : Theme.desk
        ConsoleButton {
            id: power
            objectName: "consolePower" + root.strip.channel + "_" + root.row
            visible: !root.icon
            small: true
            path: Icons.power
            iconSize: 14
            hint: root.effect.off ? qsTr("Turn on %1").arg(root.effect.name) : qsTr("Turn off %1").arg(root.effect.name)
            width: visible ? Theme.scaled(root.listed ? 26 : root.beside ? 24 : 19) : 0
            height: parent.height
            tint: root.strip.hue
            wash: root.strip.wash
            checked: root.on
            onClicked: {
                root.desk.select(root.strip.channel);
                root.desk.editor.setBypassed(root.row, !root.effect.off);
            }
        }
        ConsoleButton {
            id: label
            objectName: "consoleInsert" + root.strip.channel + "_" + root.row
            x: power.width
            // A name that needs the arrow's place has it until the arrow shows.
            width: parent.width - x - (arrow.opacity > 0 || contentItem.implicitWidth + 4 <= parent.width - x - arrow.width
                                       ? arrow.width : 0)
            height: parent.height
            small: true
            leftPadding: 2
            rightPadding: 2
            rounding: 3
            textSize: Theme.fontSmall
            iconSize: 16
            path: root.icon || root.listed ? Icons.effect(root.effect.kind) : ""
            text: root.icon ? "" : root.beside || root.listed ? root.effect.name : root.shortName
            struck: !root.on
            ink: root.on ? Theme.ink : Theme.gauge
            iconInk: !root.on ? Theme.faint : root.icon ? root.strip.hue : Theme.inkSoft
            tint: root.strip.hue
            inkOn: root.on ? root.strip.bright : Theme.gauge
            wash: "transparent"
            checked: root.chosen
            hint: qsTr("%1 · Drag to move, Ctrl+drag to copy").arg(root.effect.name)
            Accessible.name: root.effect.name
            onClicked: root.press()
            Keys.onMenuPressed: root.openMenu(true)
            Keys.onDeletePressed: root.remove()
            Keys.onPressed: event => {
                const step = event.key === Qt.Key_Up ? -1 : event.key === Qt.Key_Down ? 1 : 0;
                if (step === 0)
                    return;
                if (event.modifiers & Qt.AltModifier)
                    root.moveBy(step);
                else
                    root.strip.focusInsert(Math.max(0, root.row + step));
                event.accepted = true;
            }
            MouseArea {
                id: handle
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                // Read as the button goes down: the strip's own scroll must
                // not take the drag away.
                preventStealing: true
                drag.target: ghost
                drag.smoothed: false
                onPressed: mouse => {
                    label.quiet = true;
                    label.forceActiveFocus(Qt.MouseFocusReason);
                    ghost.x = mouse.x;
                    ghost.y = mouse.y;
                    ghost.copying = (mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                    if (mouse.button === Qt.RightButton)
                        root.openMenu(false);
                }
                onClicked: mouse => {
                    if (mouse.button === Qt.LeftButton)
                        label.click();
                }
                onReleased: {
                    if (ghost.Drag.active)
                        ghost.Drag.drop();
                }
                Item {
                    id: ghost
                    property bool copying: false
                    readonly property int origin: root.strip.channel
                    readonly property int identity: root.effect.effectId
                    Drag.active: handle.drag.active
                    Drag.keys: ["consoleEffect"]
                    Drag.source: ghost
                    Drag.hotSpot.x: 0
                    Drag.hotSpot.y: 0
                    Rectangle {
                        parent: root.desk
                        visible: ghost.Drag.active
                        z: 10
                        readonly property point pos: visible ? handle.mapToItem(root.desk, ghost.x, ghost.y) : Qt.point(0, 0)
                        x: pos.x + 8
                        y: pos.y + 5
                        width: root.width
                        height: head.height
                        color: Theme.surface
                        border.color: root.strip.hue
                        radius: 3
                        PlainLabel {
                            anchors.centerIn: parent
                            text: (ghost.copying ? "+ " : "") + root.shortName
                            color: Theme.ink
                            font.pixelSize: Theme.fontCaption
                        }
                    }
                }
            }
        }
        ConsoleButton {
            id: arrow
            anchors.right: parent.right
            visible: !root.listed && !root.icon && !root.strip.tiny
            opacity: root.strip.lit || root.beside || root.expanded || activeFocus ? 1 : 0
            small: true
            path: root.expanded ? Icons.chevronUp : Icons.chevronDown
            iconSize: 15
            width: visible ? Theme.scaled(17) : 0
            height: parent.height
            hint: root.beside ? qsTr("Its settings") : qsTr("Quick controls")
            onClicked: root.toggle()
        }
        Loader {
            active: root.reduces && root.strip.live
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            width: parent.width - power.width
            height: 2
            sourceComponent: ReductionMeter {
                line: true
                hub: root.desk.meters
                point: root.desk.editor.reductionPoint(root.strip.point)
                effectId: root.effect.effectId
                colour: Theme.solo
            }
        }
    }
    Loader {
        id: preview
        y: head.height + (root.beside ? 2 : root.strip.chain.gap)
        width: parent.width
        height: active ? (root.beside ? Theme.scaled(84) : root.strip.chain.curve) : 0
        active: root.strip.live && !root.listed && !root.icon && root.effect.effectId === root.strip.curveId
                && (root.beside ? root.expanded : root.strip.chain.curve > 0)
        sourceComponent: TrackCurve {
            card: TrackCardReader {
                document: root.desk.editor.document
                track: root.strip.channel
                active: true
            }
            visible: card.equaliserId === root.effect.effectId
            opacity: root.on ? 1 : 0.3
            grid: "transparent"
            curve: root.strip.hue
            area: Qt.alpha(root.strip.hue, 0.22)
            Accessible.ignored: true
            TapHandler { onTapped: root.press() }
        }
    }
    Loader {
        id: quick
        y: preview.active ? preview.y + preview.height + 2 : head.height + (root.beside ? 0 : root.strip.chain.gap)
        width: parent.width
        height: active ? root.strip.chain.quick : 0
        active: root.expanded && !root.beside
        sourceComponent: Row {
            id: knobs
            objectName: "consoleQuick" + root.strip.channel
            Repeater {
                // Two: what fits a column. The rest is in the inspector.
                model: root.desk.editor.openId === root.effect.effectId ? root.desk.editor.openMacros.slice(0, 2) : []
                Knob {
                    id: knob
                    required property var modelData
                    readonly property bool pointed: hovered || activeFocus
                    width: knobs.width / 2
                    height: knobs.height
                    compact: true
                    editor: root.desk.editor
                    parameter: modelData
                    value: modelData.position ?? 0
                    tint: root.strip.hue
                    onPointedChanged: editor.lightMacro(modelData.effectId ?? 0, pointed ? (modelData.macroPlace ?? -1) : -1)
                }
            }
        }
    }
    Loader {
        id: side
        y: preview.active ? preview.y + preview.height + 2 : head.height
        width: parent.width
        height: active ? implicitHeight : 0
        active: root.beside && root.expanded && root.strip.live
        sourceComponent: ConsoleSideRack {
            strip: root.strip
            effectId: root.effect.effectId
            row: root.row
        }
    }
    DropArea {
        id: target
        anchors.fill: parent
        keys: ["consoleEffect"]
        readonly property bool after: root.icon ? drag.x > width / 2 : drag.y > root.rowHeight / 2
        onContainsDragChanged: root.strip.insertOver = containsDrag
        onDropped: drop => root.desk.dropInsert(drop.source, root.strip.channel, root.row + (after ? 1 : 0))
        Rectangle {
            visible: target.containsDrag
            x: root.icon && target.after ? target.width - 2 : 0
            y: !root.icon && target.after ? target.height - 2 : 0
            width: root.icon ? 2 : parent.width
            height: root.icon ? parent.height : 2
            color: Theme.ink
        }
    }
    Loader {
        id: actions
        active: false
        sourceComponent: AppMenu {
            AppMenuItem {
                text: qsTr("Open in Track view")
                onTriggered: root.desk.openInTrack(root.strip.channel, root.row)
            }
            AppMenuItem {
                text: qsTr("Copy effect")
                onTriggered: root.desk.backend.copyEffect(root.strip.channel, root.effect.effectId)
            }
            AppMenuItem {
                text: qsTr("Duplicate")
                enabled: root.strip.inserts.length < root.desk.editor.most
                onTriggered: root.desk.backend.transfer(root.strip.channel, root.effect.effectId, root.strip.channel, root.row + 1, true)
            }
            AppMenuItem {
                text: qsTr("Move earlier")
                enabled: root.row > 0
                onTriggered: root.moveBy(-1)
            }
            AppMenuItem {
                text: qsTr("Move later")
                enabled: root.row + 1 < root.strip.inserts.length
                onTriggered: root.moveBy(1)
            }
            AppMenuItem {
                text: qsTr("Remove")
                onTriggered: root.remove()
            }
        }
    }
}
