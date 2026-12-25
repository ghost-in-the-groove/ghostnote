// SPDX-License-Identifier: AGPL-3.0-or-later
// The Effects tab with one channel (ADR-0484): every channel at the left, to go
// from one to another; its chain from left to right in the order the sound goes
// through it, the chosen effect wide; and its output at the right. Low, it is a
// row of small tiles; folded, a line; beside the score, a column.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property var desk
    /// The guitar rig the track's sound goes through before the chain, empty
    /// for none.
    property string rigName
    signal rigRequested()

    readonly property EffectChainEditor editor: desk.editor
    readonly property color tint: desk.hue(desk.channel)
    readonly property bool bus: desk.channel === -1 || desk.channel === -2
    readonly property string chainPoint: desk.channel >= 0 ? "track:" + desk.channel : editor.chain
    /// The layout of all the width, and of what the rig's door leaves. Where
    /// that would be another kind there is no door: its tab opens the rig too.
    readonly property var whole: layIn(width, desk.plan.scale)
    readonly property int doorWidth: rigName.length === 0 || whole.kind === "side" ? 0 : Theme.scaled(whole.kind === "low" ? 30 : 34)
    readonly property var beside: doorWidth > 0 ? layIn(width - doorWidth - 6, desk.plan.scale) : whole
    readonly property bool doored: doorWidth > 0 && beside.kind === whole.kind
    readonly property var laid: doored ? beside : whole
    readonly property bool side: laid.kind === "side"
    readonly property bool low: laid.kind === "low"
    /// Its mixer names the channel: nothing else has to.
    readonly property bool named: laid.mixer > 0 || laid.kind === "line"

    // `scale` is the plan's own, named for a binding to follow it.
    function layIn(room: real, scale: real): var {
        return desk.plan.track(room, height, desk.tracks.length, desk.buses.length, editor.count, bus,
                               desk.panel.docked && !desk.panel.atBottom, editor.openKind === "eq");
    }
    function step(to: int) {
        const tile = tiles.itemAt(to);
        if (!tile)
            return;
        tile.tile.choose();
        tile.tile.forceActiveFocus(Qt.TabFocusReason);
    }
    function reveal() {
        // Without waiting for the frame that would place the tiles: on a slow
        // machine it comes later than this.
        row.forceLayout();
        const at = tiles.itemAt(editor.open);
        const most = side ? strip.contentHeight - strip.height : strip.contentWidth - strip.width;
        const now = side ? strip.contentY : strip.contentX;
        // With none chosen it stays, but never past the end of a shorter chain.
        const from = !at ? now : side ? at.y : at.x;
        const to = !at ? now : side ? from + at.height - strip.height : from + at.width - strip.width;
        const next = Math.max(0, Math.min(most, Math.min(from, Math.max(now, to))));
        if (Math.abs(next - now) < 1)
            return;
        slide.stop();
        slide.to = next;
        slide.start();
    }
    onLaidChanged: revealing.restart()
    // Once every change of the chain is in.
    Timer {
        id: revealing
        interval: 0
        onTriggered: root.reveal()
    }
    Connections {
        target: root.editor
        function onOpenChanged() { revealing.restart(); }
    }

    objectName: "trackView"

    Loader {
        id: line
        anchors.fill: parent
        active: root.laid.kind === "line"
        sourceComponent: TrackLine { desk: root.desk }
    }
    // Darker under the mixer: the chain stands out of it, with its channel's row.
    Rectangle {
        visible: board.visible && mixer.active
        width: root.side ? parent.width : mixer.width + 10
        height: root.side ? mixer.height : parent.height
        color: Qt.tint(Theme.bar, Qt.alpha(Theme.desk, 0.6))
    }
    Loader {
        id: mixer
        width: root.side ? parent.width : root.laid.mixer
        height: root.side ? (active ? Math.min(root.height * 0.42, (Math.min(root.desk.tracks.length, 7) + root.desk.buses.length) * root.laid.row + Theme.scaled(30)) : 0)
                          : parent.height
        active: root.laid.mixer > 0 && root.desk.count > 0
        sourceComponent: TrackMixer {
            desk: root.desk
            laid: root.laid
        }
    }

    Rectangle {
        id: board
        visible: root.laid.kind !== "line"
        x: root.side ? 0 : mixer.width
        y: root.side ? mixer.height : 0
        width: root.width - x
        height: root.height - y
        topLeftRadius: mixer.active && !root.side ? 9 : 0
        color: Theme.bar
        readonly property int margin: root.low ? 6 : 8

        // What comes into a return, track by track.
        Item {
            id: inputs
            visible: root.laid.inputs > 0
            x: board.margin + 4
            y: board.margin
            width: root.laid.inputs - 4
            height: parent.height - 2 * y
            PlainLabel {
                id: inputsTitle
                visible: !root.low
                height: Theme.scaled(20)
                padding: 0
                verticalAlignment: Text.AlignVCenter
                text: qsTr("What comes in")
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            GridView {
                y: inputsTitle.visible ? inputsTitle.height + 4 : 0
                width: parent.width
                height: parent.height - y
                readonly property int across: root.low && root.laid.inputs > Theme.scaled(200) ? 2 : 1
                cellWidth: width / across
                cellHeight: Theme.scaled(root.low ? 29 : 32)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.bus && root.laid.inputs > 0 ? root.desk.count : 0
                ScrollBar.vertical: Scroll {}
                delegate: Item {
                    required property int index
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight
                    ConsoleInput {
                        width: parent.width - 6
                        height: parent.height - 4
                        filled: true
                        inset: 8
                        desk: root.desk
                        track: parent.index
                        field: root.desk.channel === -1 ? "reverb" : "delay"
                    }
                }
            }
        }
        // The guitar rig, which the sound goes through first.
        AbstractButton {
            id: door
            objectName: "effectsRigDoor"
            visible: root.doored
            x: board.margin + root.laid.inputs
            y: board.margin
            width: root.doorWidth
            height: parent.height - 2 * y
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Open the guitar rig %1").arg(root.rigName)
            onClicked: root.rigRequested()
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: Accessible.name
            background: Rectangle {
                radius: 9
                color: door.down ? Theme.pressed : door.hovered ? Theme.hover : "transparent"
                border.width: door.visualFocus ? 2 : 1
                border.color: door.visualFocus ? Theme.accentInk : Theme.line
            }
            contentItem: Item {
                Icon {
                    id: rigSign
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 8
                    width: 18
                    height: 18
                    path: Icons.rig
                    color: Theme.inkSoft
                }
                PlainLabel {
                    readonly property int room: parent.height - rigSign.y - rigSign.height - 16
                    visible: room > 30
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: rigSign.y + rigSign.height + 8 + (room - height) / 2
                    width: room
                    height: Theme.scaled(16)
                    padding: 0
                    rotation: 90
                    text: root.rigName
                    tells: false
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
            }
        }

        // ---- The chain --------------------------------------------------------------------
        Flickable {
            id: strip
            objectName: "effectCards"
            x: board.margin + root.laid.inputs + (door.visible ? door.width + 6 : 0)
            y: board.margin
            width: (root.side ? parent.width : output.x - 8) - x - (root.side ? board.margin : 0)
            height: parent.height - 2 * y
            contentWidth: root.side ? width : row.width
            contentHeight: root.side ? row.height : height
            clip: true
            interactive: false
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: root.side ? Flickable.VerticalFlick : Flickable.HorizontalFlick
            // Stacked, it carries the channel's output too.
            visible: root.side || root.editor.count > 0
            NumberAnimation {
                id: slide
                target: strip
                property: root.side ? "contentY" : "contentX"
                duration: Theme.calm
                easing.type: Easing.OutCubic
            }
            ScrollBar.horizontal: Scroll { visible: root.laid.overflows }
            ScrollBar.vertical: Scroll { visible: root.side && strip.contentHeight > strip.height }
            // The wheel, where no control takes it.
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => {
                    slide.stop();
                    const by = event.angleDelta.y || event.angleDelta.x;
                    if (root.side)
                        strip.contentY = Math.max(0, Math.min(Math.max(0, strip.contentHeight - strip.height), strip.contentY - by / 2));
                    else
                        strip.contentX = Math.max(0, Math.min(Math.max(0, strip.contentWidth - strip.width), strip.contentX - by));
                }
            }
            Grid {
                id: row
                // One over the other, or all in a row: more than it ever holds.
                columns: root.side ? 1 : 2 * root.editor.most
                readonly property int tall: strip.height - (root.laid.overflows && !root.side ? 11 : 0)
                TrackJoint {
                    desk: root.desk
                    slot: 0
                    side: root.side
                    visible: root.editor.count > 0
                    width: root.side ? strip.width : root.laid.joint
                    height: root.side ? 6 : row.tall
                }
                Repeater {
                    id: tiles
                    model: root.editor
                    delegate: Item {
                        id: place
                        required property int index
                        required property int effectId
                        required property string kind
                        required property string name
                        required property bool bypassed
                        readonly property alias tile: card
                        readonly property bool chosen: root.editor.open === index
                        width: root.side ? strip.width - 4 : (chosen ? root.laid.wide : root.laid.rest) + root.laid.joint
                        height: root.side ? card.height + 6 : row.tall
                        EffectTile {
                            id: card
                            desk: root.desk
                            laid: root.laid
                            chain: root.editor
                            index: place.index
                            effectId: place.effectId
                            kind: place.kind
                            name: place.name
                            bypassed: place.bypassed
                            brief: root.desk.briefOf(place.kind, place.name)
                            tint: root.tint
                            chainPoint: root.chainPoint
                            meters: root.desk.meters
                            width: root.side ? parent.width : parent.width - root.laid.joint
                            height: !root.side ? row.tall : !chosen ? Theme.scaled(42)
                                    : Theme.scaled(28 + 12 + 136 + 12 + (kind === "eq" ? 32 : 0) + root.laid.lines * 32)
                            onMenuRequested: from => root.desk.effectMenu(place.index, from)
                        }
                        TrackJoint {
                            desk: root.desk
                            slot: place.index + 1
                            side: root.side
                            x: root.side ? 0 : card.width
                            y: root.side ? card.height : 0
                            width: root.side ? parent.width : root.laid.joint
                            height: root.side ? 6 : parent.height
                        }
                    }
                }
                Loader {
                    active: root.side && root.editor.count === 0
                    visible: active
                    width: strip.width - 4
                    height: item ? item.implicitHeight + 8 : 0
                    sourceComponent: noEffects
                }
                ConsoleButton {
                    id: add
                    objectName: "effectAdd"
                    visible: root.editor.count > 0
                    width: root.side ? strip.width - 4 : root.laid.add
                    height: root.side ? Theme.scaled(34) : row.tall
                    implicitHeight: height
                    rounding: 9
                    path: Icons.plus
                    text: root.side ? qsTr("Add effect") : ""
                    hint: root.editor.full ? qsTr("%n effects at most", "", root.editor.most) : qsTr("Add effect")
                    enabled: root.editor.ready && !root.editor.full
                    onClicked: root.desk.addAt(root.desk.channel, add)
                }
                Loader {
                    active: root.side
                    visible: active
                    width: strip.width - 4
                    height: item ? item.least + 8 : 0
                    sourceComponent: TrackOutput {
                        desk: root.desk
                        channel: root.desk.channel
                        laid: root.laid
                    }
                }
            }
        }
        Loader {
            x: strip.x
            y: board.margin
            width: strip.width - 8
            height: parent.height - 2 * y
            active: !root.side && root.editor.count === 0
            sourceComponent: noEffects
        }
        Component {
            id: noEffects
            EffectsEmpty {
                objectName: "effectsEmpty"
                desk: root.desk
                low: root.low
                stacked: root.side
                most: root.side ? 3 : 0
            }
        }
        Rectangle {
            visible: output.visible
            x: output.x - 8
            y: board.margin
            width: 1
            height: parent.height - 2 * y
            color: Theme.line
        }
        Loader {
            id: output
            active: !root.side && root.laid.output > 0 && root.laid.kind !== "line"
            visible: active
            x: parent.width - width - board.margin
            y: board.margin
            width: root.laid.output - 8
            height: parent.height - 2 * y
            sourceComponent: TrackOutput {
                desk: root.desk
                channel: root.desk.channel
                laid: root.laid
            }
        }
    }
}
