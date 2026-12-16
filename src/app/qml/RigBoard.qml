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
import Ghostnote.App

Item {
    id: root

    objectName: "rigBoard"

    required property RigEditor editor
    /// The window's meters; none, no meter shows.
    property MeterHub meters: null

    /// A full view is open: the board is as tall as it needs, no more.
    readonly property bool viewing: editor.open >= 0
    /// The track's hue.
    readonly property color tint: editor.track >= 0 ? Theme.trackHue(editor.track) : Theme.accent
    /// The scroll bars take room only when there is more than fits.
    readonly property real boardRoom: Math.max(0, height - 8 - bar.height)
    readonly property alias model: board
    readonly property alias dragger: drag

    /// The card under the pointer, whose pins show, and the places on it where a
    /// cable may be taken or dropped.
    property int hover: -1
    readonly property int pinNode: drag.active ? -1 : hover >= 0 ? hover : board.cursor
    property var pins: []
    /// The pointer is over the bar of blocks.
    property bool overBar: false

    function refreshPins() {
        root.pins = root.pinNode < 0 ? [] : board.pinsOf(root.pinNode);
    }
    onPinNodeChanged: refreshPins()

    /// The pointer, or a chip of the bar, took the drag to this point of the window.
    function dragTo(scene: point) {
        const at = surface.mapFromItem(null, scene.x, scene.y);
        const over = bar.contains(bar.mapFromItem(null, scene.x, scene.y));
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
        if (root.viewing)
            board.openCursor();
    }

    Accessible.role: Accessible.List
    Accessible.name: qsTr("Board of the rig %1").arg(editor.rigName)
    Accessible.focusable: true
    activeFocusOnTab: true

    Keys.onPressed: event => {
        switch (event.key) {
        case Qt.Key_Left:
            board.step(0);
            break;
        case Qt.Key_Right:
            board.step(1);
            break;
        case Qt.Key_Up:
            board.step(2);
            break;
        case Qt.Key_Down:
            board.step(3);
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

    // Escape gives a drag up, the rig as it was, wherever the keyboard is.
    Shortcut {
        sequence: "Escape"
        enabled: drag.active
        onActivated: drag.cancel()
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
        cardWidth: Theme.boardCardWidth
        cardHeight: Theme.boardCardHeight
        columnPitch: Theme.boardColumnPitch
        rowPitch: Theme.boardRowPitch
        margin: Theme.boardMargin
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
        x: 10
        y: 4
        width: parent.width - 20
        height: root.viewing ? Math.min(board.contentHeight + 8, root.boardRoom * 0.5)
                             : root.boardRoom
        contentWidth: board.contentWidth
        contentHeight: board.contentHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.horizontal: Scroll {}
        ScrollBar.vertical: Scroll {}

        // What the pointer does on the board lies here, under the cards.
        Item {
            id: surface

            objectName: "rigBoardSurface"
            width: scroller.contentWidth
            height: scroller.contentHeight
            Accessible.ignored: true

            // A drag: a card, a cable's end or an output's cable taken at the
            // press, then carried (RigBoardDrag); nothing is there to take on
            // the bare ground.
            DragHandler {
                target: null
                acceptedButtons: Qt.LeftButton
                onActiveChanged: {
                    if (active) {
                        root.pointed = true;
                        root.forceActiveFocus();
                        root.pointed = false;
                        if (drag.begin(centroid.pressPosition.x, centroid.pressPosition.y))
                            root.dragTo(centroid.scenePosition);
                    } else {
                        drag.drop();
                    }
                }
                onCentroidChanged: {
                    if (active && drag.active)
                        root.dragTo(centroid.scenePosition);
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
            TapHandler {
                onTapped: point => root.choose(board.nodeAt(point.position.x, point.position.y))
                onDoubleTapped: point => {
                    root.choose(board.nodeAt(point.position.x, point.position.y));
                    board.openCursor();
                }
            }

            // All the cables: one item, one node.
            RigCables {
                objectName: "rigCables"
                width: parent.width
                height: parent.height
                board: board
                mono: Theme.cableMono
                stereo: Theme.cableStereo
                thickness: Theme.cableThickness
                feather: Theme.cableFeather
                stereoGap: Theme.cableGap
                taper: Theme.cableTaper
                drag: drag
                lit: drag.refused ? Theme.danger : Theme.cableLit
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
                    onSwitched: {
                        board.select(index);
                        board.toggleCursor();
                    }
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
                    color: modelData.used ? Theme.accentInk : Theme.surface
                    border.width: 1.5
                    border.color: Theme.accentInk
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

    // The open block's full view, under the board; made only while open.
    Loader {
        objectName: "rigViewLoader"
        y: scroller.y + scroller.height + 4
        width: parent.width
        height: Math.max(0, parent.height - y - bar.height)
        active: root.viewing
        visible: active
        sourceComponent: EffectView {
            objectName: "rigView"
            editor: root.editor
            files: root.editor.files
            tint: root.tint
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
        removing: root.overBar && drag.what === "card"
        onDragMoved: scene => root.dragTo(scene)
    }
}
