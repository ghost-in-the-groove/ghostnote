// SPDX-License-Identifier: AGPL-3.0-or-later
// One effect of the chain in the inspector's line (ADR-0484): its picture, a
// stroke across it when it is off, and along its foot what it takes off.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root
    required property var desk
    // A row of the chain's editor, which moves with its effect.
    required property int index
    required property int effectId
    required property string kind
    required property string name
    required property bool bypassed
    property color tint: Theme.accent
    property bool chosen: false
    readonly property bool on: !bypassed
    /// The keyboard came with the pointer: no ring.
    property bool byHand: false
    signal shown()
    signal stepped(int by)

    function moveTo(slot: int) {
        desk.backend.transfer(desk.channel, effectId, desk.channel, slot, false);
    }

    objectName: "inspectorEffect" + index
    activeFocusOnTab: true
    onActiveFocusChanged: {
        if (!activeFocus)
            byHand = false;
    }
    Accessible.role: Accessible.Button
    Accessible.name: on ? name : qsTr("%1, off").arg(name)
    Accessible.selected: chosen
    Accessible.onPressAction: shown()
    Keys.onSpacePressed: shown()
    Keys.onReturnPressed: shown()
    Keys.onDeletePressed: desk.editor.remove(index)
    Keys.onPressed: event => {
        const by = event.key === Qt.Key_Left ? -1 : event.key === Qt.Key_Right ? 1 : 0;
        if (by === 0)
            return;
        if (event.modifiers & Qt.AltModifier) {
            if (index + by >= 0 && index + by < desk.editor.count)
                moveTo(by < 0 ? index - 1 : index + 2);
        } else {
            stepped(by);
        }
        event.accepted = true;
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSmall
        color: root.chosen ? Qt.tint(Theme.bar, Qt.alpha(root.tint, 0.3)) : over.hovered ? Theme.hover : "transparent"
        border.width: root.activeFocus && !root.byHand ? 2 : 0
        border.color: Theme.accentInk
        opacity: press.dragging ? 0.35 : 1
        Icon {
            id: picture
            anchors.centerIn: parent
            width: Theme.scaled(17)
            height: width
            path: Icons.effect(root.kind)
            color: !root.on ? Theme.faint : root.chosen ? Theme.ink : Qt.tint(root.tint, Qt.alpha(Theme.ink, 0.22))
        }
        Rectangle {
            visible: !root.on
            anchors.centerIn: parent
            width: parent.width - 10
            height: 1.5
            rotation: -38
            antialiasing: true
            color: Theme.faint
        }
        Loader {
            active: ["compressor", "limiter", "multiband"].includes(root.kind)
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 1
            x: 4
            width: parent.width - 8
            height: 2
            sourceComponent: ReductionMeter {
                line: true
                hub: root.desk.meters
                point: root.desk.editor.reductionPoint(root.desk.editor.chain === "track" ? "track:" + root.desk.editor.track
                                                                                        : root.desk.editor.chain)
                effectId: root.effectId
                colour: Theme.solo
            }
        }
    }
    HoverHandler { id: over }
    ToolTip.visible: over.hovered && !press.pressed
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: qsTr("%1 · Drag to move it").arg(name)
    EffectGrip {
        id: press
        anchors.fill: parent
        desk: root.desk
        effectId: root.effectId
        name: root.name
        tint: root.tint
        onPressed: {
            root.byHand = true;
            root.forceActiveFocus(Qt.MouseFocusReason);
        }
        onClicked: root.shown()
    }
    DropArea {
        id: target
        anchors.fill: parent
        keys: ["consoleEffect"]
        readonly property bool after: drag.x > width / 2
        onDropped: drop => root.desk.dropInsert(drop.source, root.desk.channel, root.index + (after ? 1 : 0))
        Rectangle {
            visible: target.containsDrag
            x: target.after ? target.width - 1 : -1
            width: 2
            height: parent.height
            color: Theme.accentInk
        }
    }
}
