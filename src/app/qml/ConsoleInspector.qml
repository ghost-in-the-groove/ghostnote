// SPDX-License-Identifier: AGPL-3.0-or-later
// The chosen channel beside the console (ADR-0484): whose it is and its chain
// in a line, then the effect that is open with its drawing and its controls.
// Nothing in it scrolls: what does not fit goes to another page.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property var desk
    readonly property EffectChainEditor editor: desk.editor
    readonly property color tint: desk.hue(desk.channel)
    readonly property bool full: desk.plan.inspectorFull
    readonly property bool wide: desk.plan.inspectorWide
    readonly property int inner: width - 22
    /// The chain needs a line of its own: its icons leave no room for the name.
    readonly property bool twoLines: full && editor.count * Theme.scaled(27) + Theme.scaled(218) > width
    objectName: "consoleInspector"
    color: Theme.surface
    clip: true
    Accessible.role: Accessible.Pane
    Accessible.name: editor.open >= 0 ? qsTr("%1, %2").arg(editor.openName).arg(desk.nameOf(desk.channel)) : desk.nameOf(desk.channel)

    function show(row: int) {
        if (row < 0 || row >= editor.count)
            return;
        editor.current = row;
        desk.openCurrent();
    }

    // ---- Whose it is, and its chain --------------------------------------------------
    Item {
        id: top
        x: 12
        y: 5
        width: root.inner
        height: Theme.scaled(root.twoLines ? 62 : root.full ? 28 : 26)
        readonly property int line: Theme.scaled(root.full ? 28 : 26)

        AbstractButton {
            id: owner
            objectName: "inspectorChannel"
            x: -3
            height: top.line
            // As wide as its name, up to what the chain leaves.
            width: Math.min(ownerName.implicitWidth + 50, root.twoLines ? parent.width - close.width - 6
                                                                          : parent.width - close.width - chips.width - 8)
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("%1. Choose another channel").arg(root.desk.nameOf(root.desk.channel))
            background: Rectangle {
                radius: Theme.radiusSmall
                color: owner.hovered || owner.down ? Theme.hover : "transparent"
                border.width: owner.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Row {
                leftPadding: 3
                spacing: 5
                Icon {
                    width: 16
                    height: 16
                    anchors.verticalCenter: parent?.verticalCenter
                    path: root.desk.channelIcon(root.desk.channel)
                    solid: root.desk.channel >= 0
                    color: root.tint
                }
                PlainLabel {
                    id: ownerName
                    width: Math.max(0, owner.width - 50)
                    height: owner.height
                    padding: 0
                    text: root.desk.nameOf(root.desk.channel)
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: Theme.fontSmall
                    color: Theme.ink
                }
                Icon {
                    width: 12
                    height: 12
                    anchors.verticalCenter: parent?.verticalCenter
                    path: Icons.chevronDown
                    color: Theme.gauge
                }
            }
            Keys.onMenuPressed: root.desk.editIcon(root.desk.channel, owner)
            onClicked: root.desk.channelMenu(owner)
            TapHandler {
                enabled: root.desk.channel >= 0
                acceptedButtons: Qt.RightButton
                onTapped: root.desk.editIcon(root.desk.channel, owner)
            }
        }
        // The chain: a click shows an effect, a drag changes its place.
        Rectangle {
            id: chips
            visible: root.editor.count > 0
            x: root.twoLines ? 0 : close.x - width - 2
            y: root.twoLines ? top.line + Theme.scaled(6) : 0
            width: visible ? row.width + 4 : 0
            height: Theme.scaled(root.full ? 28 : 26)
            radius: Theme.radiusCard
            color: Theme.bar
            Accessible.role: Accessible.Grouping
            Accessible.name: qsTr("Effects of %1").arg(root.desk.nameOf(root.desk.channel))
            Row {
                id: row
                x: 2
                y: 2
                spacing: 1
                height: parent.height - 4
                Repeater {
                    id: links
                    model: root.editor
                    ConsoleLink {
                        desk: root.desk
                        tint: root.tint
                        height: row.height
                        // Side by side while they fit, narrower on their own line.
                        width: root.twoLines ? Math.max(Theme.scaled(20), Math.min(Theme.scaled(34), (root.inner - 4) / (root.editor.count + 1) - 1))
                                             : Theme.scaled(26)
                        chosen: root.editor.open === index
                        onShown: root.show(index)
                        onStepped: by => {
                            const to = index + by;
                            if (to < 0 || to >= links.count)
                                return;
                            root.show(to);
                            links.itemAt(to).forceActiveFocus(Qt.TabFocusReason);
                        }
                    }
                }
                ConsoleButton {
                    id: plus
                    objectName: "inspectorAdd"
                    width: Theme.scaled(24)
                    height: row.height
                    implicitHeight: height
                    path: Icons.plus
                    iconSize: 14
                    hint: qsTr("Add effect")
                    enabled: root.editor.ready && !root.editor.full
                    onClicked: root.desk.addAt(root.desk.channel, plus)
                }
            }
        }
        ConsoleButton {
            id: close
            objectName: "closeConsoleInspector"
            x: parent.width - width + 5
            width: Theme.scaled(24)
            height: top.line
            path: Icons.close
            iconSize: 15
            hint: qsTr("Close the inspector (I)")
            onClicked: root.desk.inspecting = false
        }
    }
    // ---- The open effect ----------------------------------------------------------------
    Loader {
        x: 12
        y: top.y + top.height + (root.full ? 6 : 4)
        width: root.inner
        height: Math.max(0, root.height - y - 7)
        active: root.editor.open >= 0
        sourceComponent: EffectPane {
            objectName: "inspectorEffect"
            editor: root.editor
            meters: root.desk.meters
            channel: root.desk.channel
            chainPoint: root.editor.chain === "track" ? "track:" + root.editor.track : root.editor.chain
            tint: root.tint
            wide: root.wide
            small: !root.full && !root.wide
            onFullAsked: root.desk.openInTrack(root.desk.channel, root.editor.open)
            onRemoved: root.editor.remove(root.editor.open)
        }
    }
    // Nothing on it yet: where to start.
    Loader {
        x: 12
        width: root.inner
        y: top.y + top.height + 4
        height: root.height - y
        active: root.editor.open < 0
        sourceComponent: EffectsEmpty {
            objectName: "inspectorEmpty"
            desk: root.desk
            stacked: true
            most: Math.max(1, Math.min(3, Math.floor((height - Theme.scaled(114)) / Theme.scaled(86))))
        }
    }

    // ---- Its edge ------------------------------------------------------------------------
    MouseArea {
        id: edge
        objectName: "inspectorEdge"
        property real start
        property real initial
        height: parent.height
        width: 7
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Inspector width")
        Accessible.onIncreaseAction: resizeTo(root.width + 20)
        Accessible.onDecreaseAction: resizeTo(root.width - 20)
        Keys.onLeftPressed: resizeTo(root.width + 20)
        Keys.onRightPressed: resizeTo(root.width - 20)
        function resizeTo(wanted: real) {
            root.desk.inspectorWidth = Math.round(Math.max(Theme.scaled(300), Math.min(root.desk.width * 0.6, wanted)));
        }
        onPressed: mouse => {
            start = mapToItem(root.desk, mouse.x, 0).x;
            initial = root.width;
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return;
            const moved = start - mapToItem(root.desk, mouse.x, 0).x;
            if (Math.abs(moved) > 2)
                resizeTo(initial + moved);
        }
        // As wide as the console leaves it.
        onDoubleClicked: root.desk.inspectorWidth = 0
        ToolTip.visible: containsMouse && !pressed
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: qsTr("Drag to change the width; double-click for the automatic one")
        Rectangle {
            width: edge.pressed || edge.containsMouse || edge.activeFocus ? 2 : 1
            height: parent.height
            color: edge.pressed || edge.containsMouse || edge.activeFocus ? Theme.accentInk : Theme.line
        }
    }
}
