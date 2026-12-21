// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root
    required property var strip
    required property int row
    required property var effect
    readonly property var desk: strip.desk
    readonly property bool chosen: strip.selected && desk.editor.openId === effect.effectId
    readonly property bool expanded: chosen && desk.expanded === effect.effectId
    readonly property string shortName: ({
        eq: "EQ", compressor: qsTr("Comp"), saturation: qsTr("Sat"),
        limiter: qsTr("Limit"), "transient-shaper": qsTr("Trans"), multiband: qsTr("Multi")
    })[effect.kind] ?? effect.name
    height: head.height + preview.height + quick.height
    Rectangle {
        id: head
        width: parent.width
        height: root.strip.tiny ? 19 : 23
        radius: 3
        color: root.chosen ? Qt.alpha(root.strip.hue, 0.21) : Theme.desk
        ConsoleButton {
            small: true
            path: Icons.power
            hint: root.effect.name
            width: 19
            height: parent.height
            tint: root.strip.hue
            checked: !root.effect.off
            onClicked: {
                root.desk.select(root.strip.channel);
                root.desk.editor.setBypassed(root.row, !root.effect.off);
            }
        }
        ConsoleButton {
            id: label
            x: 19
            width: parent.width - 36
            height: parent.height
            small: true
            text: root.shortName
            struck: root.effect.off
            tint: root.strip.hue
            checked: root.chosen
            hint: qsTr("%1 · Drag to move, Ctrl+drag to copy").arg(root.effect.name)
            onClicked: root.desk.inspect(root.strip.channel, root.row)
            Keys.onMenuPressed: actions.popup()
            MouseArea {
                id: handle
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                preventStealing: pressedButtons === Qt.LeftButton
                drag.target: ghost
                drag.smoothed: false
                onPressed: mouse => {
                    label.forceActiveFocus(Qt.MouseFocusReason);
                    ghost.x = mouse.x;
                    ghost.y = mouse.y;
                    ghost.copying = (mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                    if (mouse.button === Qt.RightButton)
                        actions.popup();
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
            anchors.right: parent.right
            small: true
            path: root.expanded ? Icons.chevronUp : Icons.chevronDown
            width: 17
            height: parent.height
            hint: qsTr("Quick controls")
            onClicked: {
                const wasOpen = root.expanded;
                root.desk.select(root.strip.channel);
                root.desk.editor.current = root.row;
                root.desk.openCurrent();
                root.desk.expanded = wasOpen ? 0 : root.effect.effectId;
            }
        }
    }
    Loader {
        id: preview
        y: head.height
        width: parent.width
        height: active ? 34 : 0
        active: root.strip.live && root.strip.track && root.effect.kind === "eq" && !root.desk.compact
        sourceComponent: TrackCurve {
            card: TrackCardReader {
                document: root.desk.editor.document
                track: root.strip.channel
                active: true
            }
            visible: card.equaliserId === root.effect.effectId
            grid: Theme.line
            curve: root.strip.hue
            area: Qt.alpha(root.strip.hue, 0.22)
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: root.effect.name
            Accessible.onPressAction: root.desk.inspect(root.strip.channel, root.row)
            Keys.onReturnPressed: root.desk.inspect(root.strip.channel, root.row)
            Keys.onSpacePressed: root.desk.inspect(root.strip.channel, root.row)
            Rectangle {
                anchors.fill: parent
                visible: parent.activeFocus
                color: "transparent"
                border.color: Theme.accentInk
            }
            TapHandler { onTapped: root.desk.inspect(root.strip.channel, root.row) }
        }
    }
    Loader {
        id: quick
        y: preview.y + preview.height
        width: parent.width
        height: active ? 55 : 0
        active: root.expanded
        sourceComponent: Flickable {
            contentWidth: knobs.width
            clip: true
            MacroKnobs {
                id: knobs
                editor: root.desk.editor
                macros: root.desk.editor.openMacros
                tint: root.strip.hue
            }
        }
    }
    DropArea {
        id: target
        anchors.fill: parent
        keys: ["consoleEffect"]
        readonly property bool after: drag.y > height / 2
        onDropped: drop => {
            const src = drop.source;
            root.desk.dropInsert(src, root.strip.channel, root.row + (after ? 1 : 0));
        }
        Rectangle {
            visible: target.containsDrag
            y: target.after ? target.height - 2 : 0
            width: parent.width
            height: 2
            color: root.strip.hue
        }
    }
    Loader {
        id: actions
        active: false
        function popup() {
            active = true;
            item.popup();
        }
        sourceComponent: AppMenu {
            AppMenuItem {
                text: qsTr("Full editor")
                onTriggered: {
                    root.desk.inspect(root.strip.channel, root.row);
                    root.desk.changeMode(2);
                }
            }
            AppMenuItem {
                text: qsTr("Copy effect")
                onTriggered: root.desk.backend.copyEffect(root.strip.channel, root.effect.effectId)
            }
            AppMenuItem {
                text: qsTr("Move earlier")
                enabled: root.row > 0
                onTriggered: root.desk.backend.transfer(root.strip.channel, root.effect.effectId, root.strip.channel, root.row - 1, false)
            }
            AppMenuItem {
                text: qsTr("Move later")
                enabled: root.row + 1 < root.strip.inserts.length
                onTriggered: root.desk.backend.transfer(root.strip.channel, root.effect.effectId, root.strip.channel, root.row + 2, false)
            }
            AppMenuItem {
                text: qsTr("Duplicate")
                onTriggered: root.desk.backend.transfer(root.strip.channel, root.effect.effectId, root.strip.channel, root.row + 1, true)
            }
            AppMenuItem {
                text: qsTr("Remove")
                onTriggered: {
                    root.desk.select(root.strip.channel);
                    root.desk.editor.remove(root.row);
                }
            }
        }
    }
}
