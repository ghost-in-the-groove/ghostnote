// SPDX-License-Identifier: AGPL-3.0-or-later
// The board of a rig as the Rig tab shows it in the strip's place (ADR-0441,
// section 6): the rig's input, its blocks and its output as small cards, left
// to right, with the cables between them, one line for a mono signal and two for
// a stereo one. A card is made once for its block and moved; the cables are one
// scene-graph item. The block chosen has its full view under the board, as under
// the strip. A board too wide for its room scrolls and keeps the chosen block in
// sight. It is one stop of Tab: Left and Right follow the cables, Up and Down
// change path, Enter opens the block, Space switches it and Delete takes it out;
// to a screen reader it is a list in running order and the cables are not read.
//
// Edited by the pointer as well as by commands (ADR-0441, section 6): a card is
// dragged to a free cell, onto a cable or onto the bar; a cable is taken by its
// end or drawn from an output to an input; a block is dragged in from the bar
// of blocks. All of it is RigBoardDrag's: while one lasts the rig does not
// change, only the dragged card and the cables' vertices move, Escape gives
// everything back, and what the song would refuse is said by the pointer before
// the drop. Nothing needs a drag: Sound > Rig has each edit as a command.
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    objectName: "rigBoard"

    required property RigEditor editor

    required property var portraits
    signal inputRequested()
    signal effectsRequested()
    signal detailsRequested()

    property real zoom: 1
    readonly property real pitch: Math.round(Math.max(130, Math.min(256, (width - 10) / (editor.count + 2))) * zoom)
    readonly property int toolRoom: !adding && height >= 118 ? 32 : 0
    readonly property real cellHeight: 2 * Math.round(Math.max(42, Math.min(110, height - 42 - toolRoom, width * 0.079)) * zoom / 2)
    readonly property bool adding: !bar.away
    function showBlocks() {
        BlockBarState.folded = false;
        bar.openedByHand = true;
    }

    readonly property alias model: board
    readonly property alias dragger: drag

    /// The card under the pointer, whose pins show, and the places on it where a
    /// cable may be taken or dropped.
    property int hover: -1
    readonly property int pinNode: drag.active ? -1 : hover >= 0 ? hover : activeFocus ? board.cursor : -1
    property var pins: []
    /// The pointer is over the bar of blocks.
    property bool overBar: false

    function refreshPins() {
        root.pins = root.pinNode < 0 ? [] : board.pinsOf(root.pinNode);
    }
    onPinNodeChanged: refreshPins()

    /// Where the pointer was last, in the window, while a drag lasts: the board
    /// scrolls by itself when it nears an edge, and the drag follows.
    property point lastScene: Qt.point(0, 0)
    /// How near the edge of the board's room, in pixels, scrolls it, and the
    /// most it scrolls in one tick.
    readonly property real edgeReach: 36
    readonly property real edgeSpeed: 16

    /// How far to scroll along one axis for a pointer `at` of a room `size` long:
    /// none in the middle, more the nearer the edge, and none where the content
    /// has no more to show that way.
    function edgePush(at: real, size: real, offset: real, content: real): real {
        let push = 0;
        if (at < root.edgeReach)
            push = -root.edgeSpeed * (1 - Math.max(0, at) / root.edgeReach);
        else if (at > size - root.edgeReach)
            push = root.edgeSpeed * (1 - Math.max(0, size - at) / root.edgeReach);
        const room = content - size;
        if (push < 0 && offset <= 0 || push > 0 && offset >= room)
            return 0;
        return Math.max(-offset, Math.min(room - offset, push));
    }

    /// The pointer, or a chip of the bar, took the drag to this point of the window.
    function dragTo(scene: point) {
        root.lastScene = scene;
        const at = surface.mapFromItem(null, scene.x, scene.y);
        const over = bar.visible && bar.contains(bar.mapFromItem(null, scene.x, scene.y));
        root.overBar = over;
        drag.move(at.x, at.y, over);
    }

    /// A pointer, not the Tab key, is giving the board the keyboard.
    property bool pointed: false

    /// Chooses the card at `node`; with a full view open the view follows.
    function choose(node: int) {
        root.pointed = true;
        root.forceActiveFocus();
        root.pointed = false;
        if (!board.select(node))
            return;
        if (!board.openCursor()) {
            if (node === 0) root.inputRequested();
            else root.effectsRequested();
        }
    }

    Accessible.role: Accessible.List
    Accessible.name: qsTr("Board of the rig %1").arg(editor.rigName)
    Accessible.focusable: true
    activeFocusOnTab: true

    Keys.onPressed: event => {
        // Shift keeps where the choice was, so several blocks are chosen together.
        const several = (event.modifiers & Qt.ShiftModifier) !== 0;
        switch (event.key) {
        case Qt.Key_Left:
            several ? board.extendStep(0) : board.step(0);
            break;
        case Qt.Key_Right:
            several ? board.extendStep(1) : board.step(1);
            break;
        case Qt.Key_Up:
            several ? board.extendStep(2) : board.step(2);
            break;
        case Qt.Key_Down:
            several ? board.extendStep(3) : board.step(3);
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            board.openCursor();
            break;
        case Qt.Key_Space:
            board.toggleCursor();
            break;
        case Qt.Key_Delete:
        case Qt.Key_Backspace:
            board.removeCursor();
            break;
        default:
            return;
        }
        event.accepted = true;
    }
    // Entering the board puts the keyboard on a block, the one chosen or the first.
    onActiveFocusChanged: {
        if (root.activeFocus && !root.pointed && board.cursor < 0)
            board.step(1);
    }

    // Escape, an undo and a redo give a drag up, the rig as it was.
    HeldDrag {
        held: drag.active
        history: root.editor
        onEscaped: drag.cancel()
        onStepping: drag.cancel()
    }

    // Near an edge a drag scrolls the board, 30 times a second; it runs only
    // then.
    Timer {
        id: edgeScroll

        objectName: "rigEdgeScroll"
        readonly property point at: scroller.mapFromItem(null, root.lastScene.x, root.lastScene.y)
        readonly property real pushX: root.edgePush(at.x, scroller.width, scroller.contentX,
                                                    scroller.contentWidth)
        readonly property real pushY: root.edgePush(at.y, scroller.height, scroller.contentY,
                                                    scroller.contentHeight)

        interval: 33
        repeat: true
        running: drag.active && !root.overBar && (pushX !== 0 || pushY !== 0)
        onTriggered: {
            scroller.contentX += pushX;
            scroller.contentY += pushY;
            root.dragTo(root.lastScene);
        }
    }

    RigBoardDrag {
        id: drag

        objectName: "rigBoardDrag"
        board: board
        onActiveChanged: {
            if (!active)
                root.overBar = false;
        }
    }

    RigBoardModel {
        id: board

        objectName: "rigBoardModel"
        editor: root.editor
        cardWidth: Math.round(Math.min(212 * root.zoom, root.pitch - 30 * root.zoom))
        cardHeight: root.cellHeight
        columnPitch: root.pitch
        rowPitch: root.cellHeight + 34
        margin: 9
        pinRadius: Theme.boardPinRadius
        onCablesChanged: root.refreshPins()
        // The chosen block stays in sight.
        onCursorChanged: {
            const at = board.cursorRect;
            if (at.width <= 0)
                return;
            if (at.x < scroller.contentX)
                scroller.contentX = Math.max(0, at.x - Theme.boardMargin);
            else if (at.x + at.width > scroller.contentX + scroller.width)
                scroller.contentX = Math.min(Math.max(0, scroller.contentWidth - scroller.width),
                                             at.x + at.width + Theme.boardMargin - scroller.width);
            if (at.y < scroller.contentY)
                scroller.contentY = Math.max(0, at.y - Theme.boardMargin);
            else if (at.y + at.height > scroller.contentY + scroller.height)
                scroller.contentY = Math.min(Math.max(0, scroller.contentHeight - scroller.height),
                                             at.y + at.height + Theme.boardMargin - scroller.height);
        }
    }

    Flickable {
        id: scroller

        objectName: "rigBoardScroller"
        width: parent.width
        height: Math.max(0, root.height - (root.adding ? bar.height : root.toolRoom))
        contentWidth: Math.max(width, board.contentWidth)
        contentHeight: Math.max(height, board.contentHeight + 18)
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.horizontal: Scroll { follows: false }
        ScrollBar.vertical: Scroll { follows: false }

        // What the pointer does on the board lies here, under the cards.
        Item {
            id: surface

            objectName: "rigBoardSurface"
            x: Math.round((scroller.contentWidth - width) / 2)
            y: Math.max(0, Math.round((scroller.contentHeight - height - 18) / 2))
            width: board.contentWidth
            height: board.contentHeight
            Accessible.ignored: true

            // A drag: a card, a cable's end or an output's cable taken at the
            // press, then carried (RigBoardDrag); nothing is there to take on
            // the bare ground.
            // On the bare ground it moves the view instead, as dragging a page does.
            DragHandler {
                id: grab

                property bool panning: false
                property point panFrom: Qt.point(0, 0)
                property point panScene: Qt.point(0, 0)

                target: null
                acceptedButtons: Qt.LeftButton
                onActiveChanged: {
                    if (active) {
                        root.pointed = true;
                        root.forceActiveFocus();
                        root.pointed = false;
                        if (drag.begin(centroid.pressPosition.x, centroid.pressPosition.y)) {
                            root.dragTo(centroid.scenePosition);
                        } else {
                            // `panScene` is where the press was, in the window.
                            const press = surface.mapToItem(null, centroid.pressPosition.x,
                                                            centroid.pressPosition.y);
                            panning = true;
                            panFrom = Qt.point(scroller.contentX, scroller.contentY);
                            panScene = Qt.point(press.x, press.y);
                        }
                    } else {
                        panning = false;
                        drag.drop();
                    }
                }
                onCentroidChanged: {
                    if (!active)
                        return;
                    if (drag.active) {
                        root.dragTo(centroid.scenePosition);
                    } else if (panning) {
                        const to = centroid.scenePosition;
                        scroller.contentX = Math.max(0, Math.min(scroller.contentWidth - scroller.width,
                                                                 panFrom.x - (to.x - panScene.x)));
                        scroller.contentY = Math.max(0, Math.min(scroller.contentHeight - scroller.height,
                                                                 panFrom.y - (to.y - panScene.y)));
                    }
                }
            }
            // The pins of the card under the pointer show.
            HoverHandler {
                cursorShape: drag.active ? (drag.refused ? Qt.ForbiddenCursor : Qt.ClosedHandCursor)
                                         : Qt.ArrowCursor
                onPointChanged: root.hover = drag.active ? -1
                                                         : board.nodeAt(point.position.x, point.position.y)
                onHoveredChanged: {
                    if (!hovered)
                        root.hover = -1;
                }
            }
            // Shift+click adds the blocks between to those chosen.
            TapHandler {
                acceptedModifiers: Qt.ShiftModifier
                onTapped: point => {
                    if (!board.extend(board.nodeAt(point.position.x, point.position.y)))
                        root.choose(board.nodeAt(point.position.x, point.position.y));
                }
            }
            TapHandler {
                acceptedModifiers: Qt.NoModifier
                onTapped: point => root.choose(board.nodeAt(point.position.x, point.position.y))
                onDoubleTapped: point => {
                    if (board.select(board.nodeAt(point.position.x, point.position.y)) && board.openCursor())
                        root.detailsRequested();
                }
            }

            // The scene graph draws the patch leads in a single node. The
            // software backend uses the same routed points with Qt Quick Shapes.
            RigCables {
                id: cables
                visible: surface.GraphicsInfo.api !== GraphicsInfo.Software
                objectName: "rigCables"
                width: parent.width
                height: parent.height
                board: board
                mono: RigIcons.mint
                stereo: RigIcons.mint
                thickness: Theme.cableThickness
                feather: Theme.cableFeather
                stereoGap: Theme.cableGap
                taper: Theme.cableTaper
                drag: drag
                lit: drag.refused ? Theme.danger : Theme.cableLit
            }

            Repeater {
                model: surface.GraphicsInfo.api === GraphicsInfo.Software ? cables.paths : []
                delegate: Shape {
                    id: stroke
                    required property var modelData
                    width: surface.width
                    height: surface.height
                    ShapePath {
                        strokeColor: stroke.modelData.colour
                        strokeWidth: cables.thickness
                        capStyle: ShapePath.RoundCap
                        joinStyle: ShapePath.RoundJoin
                        fillColor: "transparent"
                        PathPolyline { path: stroke.modelData.points }
                    }
                }
            }

            // The cell a card dropped here would keep.
            Rectangle {
                objectName: "rigDropCell"
                visible: drag.active && drag.cell.width > 0
                x: drag.cell.x
                y: drag.cell.y
                width: drag.cell.width
                height: drag.cell.height
                radius: Theme.radiusCard
                color: Qt.alpha(drag.refused ? Theme.danger : Theme.accentInk, 0.1)
                border.width: 1
                border.color: drag.refused ? Theme.danger : Theme.accentInk
                Accessible.ignored: true
            }

            Repeater {
                model: board

                delegate: RigBoardCard {
                    editor: root.editor
                    portraits: root.portraits
                    patch: board
                    width: board.cardWidth
                    height: board.cardHeight
                    cursor: board.cursor === index
                    held: root.activeFocus
                    opened: isBlock && root.editor.openId === blockId
                    missingName: root.editor.files.missingNames[String(blockId)] ?? ""
                    dragging: drag.active && drag.what === "card" && drag.node === index
                    // The card in the hand follows the pointer; the others stand.
                    x: dragging ? drag.cardPos.x : cardX
                    y: dragging ? drag.cardPos.y : cardY
                    z: dragging ? 4 : 0
                    opacity: dragging ? 0.88 : 1
                    onClipCleared: root.editor.costs.clearClip(isBlock ? blockId : 0)
                }
            }

            // Where a cable can be taken or dropped, on the card under the pointer
            // or the one chosen.
            Repeater {
                model: root.pins

                delegate: Rectangle {
                    required property var modelData

                    x: modelData.x - Theme.boardPinRadius / 2
                    y: modelData.y - Theme.boardPinRadius / 2
                    width: Theme.boardPinRadius
                    height: width
                    radius: width / 2
                    z: 3
                    color: modelData.used ? RigIcons.mint : RigIcons.well
                    border.width: 1.5
                    border.color: RigIcons.mint
                    Accessible.ignored: true
                }
            }

            // The pin a cable dropped here would enter.
            Rectangle {
                objectName: "rigDropPin"
                visible: drag.active && drag.hasPin
                x: drag.pin.x - Theme.boardPinRadius
                y: drag.pin.y - Theme.boardPinRadius
                width: Theme.boardPinRadius * 2
                height: width
                radius: width / 2
                z: 3
                color: Qt.alpha(drag.refused ? Theme.danger : Theme.accentInk, 0.25)
                border.width: 2
                border.color: drag.refused ? Theme.danger : Theme.accentInk
                Accessible.ignored: true
            }

            // The place a block would take on the cable that is lit.
            Rectangle {
                objectName: "rigDropMark"
                visible: drag.active && drag.lit >= 0
                x: drag.litAt.x - width / 2
                y: drag.litAt.y - height / 2
                width: 14
                height: 14
                radius: 7
                z: 3
                color: drag.refused ? Theme.danger : Theme.accentInk
                border.width: 2
                border.color: Theme.surface
                Accessible.ignored: true
            }
        }
    }

    // What the drop would do, or why not, by the pointer. A card over the bar is
    // told there.
    Rectangle {
        id: tip

        objectName: "rigDragTip"
        readonly property point at: surface.mapToItem(root, drag.pointer.x, drag.pointer.y)

        visible: drag.active && drag.message.length > 0 && !(root.overBar && drag.what === "card")
        x: Math.max(4, Math.min(root.width - width - 4, at.x + 14))
        y: Math.max(4, Math.min(root.height - height - 4, at.y + 18))
        z: 20
        width: Math.min(root.width - 8, tipText.implicitWidth + 16)
        height: tipText.implicitHeight + 10
        radius: Theme.radiusSmall
        color: drag.refused ? Theme.dangerSurface : Theme.surface
        border.width: 1
        border.color: drag.refused ? Theme.danger : Theme.accentInk
        Accessible.ignored: true

        PlainLabel {
            id: tipText

            x: 8
            y: 5
            width: Math.min(root.width - 24, implicitWidth)
            text: drag.message
            font.pixelSize: Theme.fontBody
            color: drag.refused ? Theme.dangerInk : Theme.ink
            Accessible.ignored: true
        }
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.showBlocks()
    }
    Row {
        x: root.width > 1100 ? 34 : 12
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 5
        visible: root.toolRoom > 0
        spacing: 6
        Rectangle {
            visible: root.width > 270
            height: 28
            width: buttons.width + 6
            radius: 6
            color: RigIcons.panel
            border.color: RigIcons.edge
            Row {
                id: buttons
                anchors.centerIn: parent
                RigTool {
                    width: 28; height: 24
                    path: Icons.minus
                    enabled: root.zoom > 0.65
                    tip: qsTr("Zoom out")
                    onClicked: root.zoom = Math.max(0.65, root.zoom - 0.1)
                }
                RigTool {
                    height: 24
                    text: Math.round(root.zoom * 100) + " %"
                    tip: qsTr("Reset zoom")
                    onClicked: root.zoom = 1
                }
                RigTool {
                    width: 28; height: 24
                    path: Icons.plus
                    tip: qsTr("Zoom in")
                    enabled: root.zoom < 2
                    onClicked: root.zoom = Math.min(2, root.zoom + 0.1)
                }
                RigTool {
                    width: 28; height: 24
                    path: RigIcons.expand
                    tip: qsTr("Show all")
                    onClicked: {
                        root.zoom = Math.max(0.5, Math.min(1, root.zoom * root.width / board.contentWidth,
                                                            root.zoom * (scroller.height - 18) / board.contentHeight));
                    }
                }
            }
        }
        RigTool {
            objectName: "rigBoardAdd"
            height: 28
            framed: true
            path: Icons.plus
            text: qsTr("Block")
            tip: qsTr("Show the bar of blocks")
            onClicked: root.showBlocks()
        }
    }

    // The blocks to add, at the bottom.
    BlockBar {
        id: bar

        objectName: "blockBar"
        y: parent.height - height
        width: parent.width
        board: board
        drag: drag
        squeezed: true
        visible: root.adding
        removing: root.overBar && drag.what === "card"
        onDragMoved: scene => root.dragTo(scene)
    }
}
