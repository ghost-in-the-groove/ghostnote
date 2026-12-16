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
    readonly property real boardRoom: Math.max(0, height - 8)
    readonly property alias model: board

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
            width: scroller.contentWidth
            height: scroller.contentHeight
            Accessible.ignored: true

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
                lit: Theme.cableLit
                thickness: Theme.cableThickness
                feather: Theme.cableFeather
                stereoGap: Theme.cableGap
                taper: Theme.cableTaper
            }

            Repeater {
                model: board

                delegate: RigBoardCard {
                    cursor: board.cursor === index
                    held: root.activeFocus
                    opened: isBlock && root.editor.openId === blockId
                    missingName: root.editor.files.missingNames[String(blockId)] ?? ""
                    onSwitched: {
                        board.select(index);
                        board.toggleCursor();
                    }
                }
            }
        }
    }

    // The open block's full view, under the board; made only while open.
    Loader {
        objectName: "rigViewLoader"
        y: scroller.y + scroller.height + 4
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: root.viewing
        visible: active
        sourceComponent: EffectView {
            objectName: "rigView"
            editor: root.editor
            files: root.editor.files
            tint: root.tint
        }
    }
}
