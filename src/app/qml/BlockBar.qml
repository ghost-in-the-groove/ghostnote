// SPDX-License-Identifier: AGPL-3.0-or-later
// The bar of blocks at the bottom of the rig's board (ADR-0441, section 6): a
// tab for the blocks the player starred and one for each category (drive,
// dynamics, filter and wah, pitch, modulation, delay, reverb, amp, cabinet,
// utility), and a search field over all of them. A block is dragged from it
// onto a cable or a card, or added after the one chosen with Enter or a double
// click; F stars it. A card dragged onto the bar is taken out of the rig, and
// the bar says so. It folds away and remembers it (BlockBarState).
//
// Three stops of Tab beside the fold button: the tabs (Left and Right choose
// one), the search field and the list of blocks (Left and Right move along it,
// Enter adds, F stars). What a pointer does with the chips is the chips' own
// handlers, on items a screen reader skips: the list says what it holds.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    objectName: "blockBar"

    required property RigBoardModel board
    required property RigBoardDrag drag
    /// The room is short (a block's full view is open in a low panel): the bar
    /// folds by itself, and unfolds when the room returns. A click on its button
    /// opens it anyway until then.
    property bool squeezed: false
    property bool openedByHand: false
    readonly property bool away: BlockBarState.folded || (root.squeezed && !root.openedByHand)
    onSqueezedChanged: {
        if (!root.squeezed)
            root.openedByHand = false;
    }
    /// A card is over the bar: it takes it away.
    property bool removing: false
    /// The name of the block being dragged in from here.
    property string draggedName

    /// A chip was dragged to this point of the window.
    signal dragMoved(point scene)

    readonly property real headHeight: Theme.control + 8
    readonly property real bodyHeight: 40
    readonly property var kinds: root.board.blockKinds()
    readonly property var tabNames: [qsTr("Favourites")].concat(root.board.categoryNames())
    readonly property string query: search.text.trim().toLowerCase()
    /// What the list holds: the matches over every category, or the tab's.
    readonly property var shown: {
        const wanted = root.query;
        const tab = BlockBarState.tab;
        const starred = BlockBarState.favourites;
        return root.kinds.filter(entry => wanted.length > 0
            ? entry.name.toLowerCase().indexOf(wanted) >= 0
              || root.tabNames[entry.category + 1].toLowerCase().indexOf(wanted) >= 0
            : tab === 0 ? starred.indexOf(entry.kind) >= 0 : entry.category + 1 === tab);
    }
    property int cursor: 0
    readonly property var current: cursor >= 0 && cursor < shown.length ? shown[cursor] : null

    /// Adds the block `kind` after the card chosen on the board.
    function add(kind: string) {
        root.board.addAfterCursor(kind);
    }

    height: root.away ? headHeight : headHeight + bodyHeight + 8
    color: Theme.surface
    onShownChanged: cursor = Math.min(cursor, Math.max(0, shown.length - 1))

    // The line above it.
    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
        Accessible.ignored: true
    }

    IconButton {
        id: fold

        objectName: "blockBarFold"
        x: 8
        y: 4
        iconPath: root.away ? Icons.chevronUp : Icons.chevronDown
        tip: root.away ? qsTr("Show the bar of blocks") : qsTr("Fold the bar of blocks away")
        onClicked: {
            if (root.away) {
                BlockBarState.folded = false;
                root.openedByHand = root.squeezed;
            } else if (root.squeezed && root.openedByHand) {
                root.openedByHand = false;
            } else {
                BlockBarState.folded = true;
            }
        }
    }

    // The tabs: one stop of Tab, Left and Right choose.
    Item {
        id: tabs

        objectName: "blockTabs"
        x: fold.x + fold.width + 6
        y: 4
        width: Math.max(0, parent.width - x - search.width - 16)
        height: Theme.tool
        clip: true
        activeFocusOnTab: true
        Accessible.role: Accessible.PageTabList
        Accessible.name: qsTr("Categories of blocks")
        Accessible.description: root.tabNames[BlockBarState.tab]
        Accessible.focusable: true

        /// How far the row of tabs is scrolled: the tab chosen stays in sight.
        property real scroll: 0
        readonly property real reach: Math.max(0, tabRow.width + 4 - width)

        function reveal() {
            const chosen = tabRepeater.itemAt(BlockBarState.tab);
            if (chosen === null)
                return;
            if (chosen.x < scroll)
                scroll = chosen.x;
            else if (chosen.x + chosen.width + 4 > scroll + width)
                scroll = chosen.x + chosen.width + 4 - width;
            scroll = Math.max(0, Math.min(reach, scroll));
        }
        onReachChanged: reveal()
        Connections {
            target: BlockBarState
            function onTabChanged() { tabs.reveal(); }
        }
        WheelHandler {
            onWheel: event => tabs.scroll = Math.max(0, Math.min(
                tabs.reach,
                tabs.scroll - (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x)))
        }

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Left)
                BlockBarState.tab = Math.max(0, BlockBarState.tab - 1);
            else if (event.key === Qt.Key_Right)
                BlockBarState.tab = Math.min(10, BlockBarState.tab + 1);
            else
                return;
            event.accepted = true;
        }

        Rectangle {
            visible: tabs.activeFocus
            anchors.fill: parent
            radius: Theme.radiusSmall
            color: "transparent"
            border.width: 2
            border.color: Theme.accentInk
            Accessible.ignored: true
        }
        Row {
            id: tabRow

            x: 2 - tabs.scroll
            y: 3
            spacing: 2

            Repeater {
                id: tabRepeater

                model: root.tabNames

                delegate: Rectangle {
                    id: tab

                    required property string modelData
                    required property int index
                    readonly property bool chosen: BlockBarState.tab === index && root.query.length === 0

                    width: tabLabel.implicitWidth + (index === 0 ? 14 : 16)
                    height: Theme.tool - 6
                    radius: Theme.radiusSmall
                    color: chosen ? Theme.accentWash : tabHover.hovered ? Theme.hover : "transparent"
                    Accessible.ignored: true

                    HoverHandler { id: tabHover }
                    TapHandler {
                        onTapped: BlockBarState.tab = tab.index
                    }
                    Icon {
                        visible: tab.index === 0
                        anchors.centerIn: parent
                        width: 14
                        height: 14
                        path: Icons.star
                        lineWidth: 1.5
                        color: tab.chosen ? Theme.accentInk : Theme.inkSoft
                        Accessible.ignored: true
                    }
                    PlainLabel {
                        id: tabLabel

                        visible: tab.index > 0
                        anchors.centerIn: parent
                        text: tab.modelData
                        font.pixelSize: Theme.fontCaption
                        color: tab.chosen ? Theme.accentInk : Theme.ink
                        Accessible.ignored: true
                    }
                }
            }
        }
    }

    Field {
        id: search

        objectName: "blockSearch"
        x: parent.width - width - 8
        y: 4
        width: 150
        implicitHeight: Theme.tool
        placeholderText: qsTr("Search blocks")
        Accessible.name: qsTr("Search blocks")
        Keys.onReturnPressed: root.shown.length > 0 && root.add(root.shown[0].kind)
        Keys.onEnterPressed: root.shown.length > 0 && root.add(root.shown[0].kind)
        Keys.onDownPressed: list.forceActiveFocus()
    }

    // The blocks, one row: one stop of Tab. A row of chips made for what it
    // holds and moved along under its edges, not a view that makes and drops
    // its delegates as it scrolls.
    Item {
        id: list

        readonly property real chipWidth: 156
        readonly property real gap: 6
        readonly property real reach: Math.max(0, root.shown.length * (chipWidth + gap) - gap - width)
        /// How far the row is scrolled.
        property real scroll: 0

        /// Brings the chip at `index` into sight.
        function reveal(index: int) {
            const left = index * (chipWidth + gap);
            if (left < scroll)
                scroll = left;
            else if (left + chipWidth > scroll + width)
                scroll = left + chipWidth - width;
            scroll = Math.max(0, Math.min(reach, scroll));
        }

        objectName: "blockList"
        visible: !root.away
        x: 8
        y: root.headHeight
        width: parent.width - 16
        height: root.bodyHeight
        clip: true
        activeFocusOnTab: true
        onReachChanged: scroll = Math.max(0, Math.min(reach, scroll))
        Accessible.role: Accessible.List
        Accessible.name: root.current ? qsTr("Blocks to add: %1").arg(root.current.name)
                                      : qsTr("Blocks to add")
        Accessible.description: qsTr("Left and Right move, Enter adds after the chosen block, F stars")
        Accessible.focusable: true

        Keys.onPressed: event => {
            switch (event.key) {
            case Qt.Key_Left:
                root.cursor = Math.max(0, root.cursor - 1);
                break;
            case Qt.Key_Right:
                root.cursor = Math.min(root.shown.length - 1, root.cursor + 1);
                break;
            case Qt.Key_Home:
                root.cursor = 0;
                break;
            case Qt.Key_End:
                root.cursor = Math.max(0, root.shown.length - 1);
                break;
            case Qt.Key_Return:
            case Qt.Key_Enter:
                if (root.current)
                    root.add(root.current.kind);
                break;
            case Qt.Key_F:
                if (root.current)
                    BlockBarState.toggleFavourite(root.current.kind);
                break;
            default:
                return;
            }
            list.reveal(Math.max(0, root.cursor));
            event.accepted = true;
        }
        // A wheel scrolls it along, as it does not flick under the hand.
        WheelHandler {
            onWheel: event => list.scroll = Math.max(0, Math.min(
                list.reach,
                list.scroll - (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x)))
        }

        Repeater {
            model: root.shown

            delegate: Rectangle {
                id: chip

                required property var modelData
                required property int index
                readonly property bool chosen: root.cursor === index
                readonly property bool starred: BlockBarState.favourites.indexOf(modelData.kind) >= 0

                objectName: "blockChip"
                x: index * (list.chipWidth + list.gap) - list.scroll
                width: list.chipWidth
                height: list.height - 4
                radius: Theme.radiusSmall
                color: chosen && list.activeFocus ? Theme.accentWash : chipHover.hovered ? Theme.hover : "transparent"
                border.width: chosen && list.activeFocus ? 2 : 1
                border.color: chosen && list.activeFocus ? Theme.accentInk : Theme.line
                Accessible.ignored: true

                HoverHandler { id: chipHover }
                TapHandler {
                    onTapped: point => {
                        root.cursor = chip.index;
                        list.forceActiveFocus();
                        if (point.position.x > chip.width - 26)
                            BlockBarState.toggleFavourite(chip.modelData.kind);
                    }
                    onDoubleTapped: point => {
                        if (point.position.x <= chip.width - 26)
                            root.add(chip.modelData.kind);
                    }
                }
                DragHandler {
                    id: dragger

                    target: null
                    onActiveChanged: {
                        if (active) {
                            root.cursor = chip.index;
                            root.draggedName = chip.modelData.name;
                            root.drag.beginBlock(chip.modelData.kind);
                            root.dragMoved(centroid.scenePosition);
                        } else {
                            root.drag.drop();
                        }
                    }
                    onCentroidChanged: {
                        if (active)
                            root.dragMoved(centroid.scenePosition);
                    }
                }
                Rectangle {
                    x: 6
                    y: 7
                    width: 3
                    height: parent.height - 14
                    radius: 1.5
                    color: Theme.categoryHue(chip.modelData.category)
                    Accessible.ignored: true
                }
                Icon {
                    x: 14
                    y: (parent.height - height) / 2
                    width: 16
                    height: 16
                    lineWidth: 1.6
                    path: Icons.categories[chip.modelData.category]
                    color: Theme.categoryHue(chip.modelData.category)
                    Accessible.ignored: true
                }
                PlainLabel {
                    x: 36
                    // The star's room is the name's while there is no star.
                    width: parent.width - 36 - (starIcon.visible ? 26 : 6)
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    text: chip.modelData.name
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontBody
                    color: Theme.ink
                    Accessible.ignored: true
                    ToolTip.visible: chipHover.hovered && truncated
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: chip.modelData.name
                }
                Icon {
                    id: starIcon

                    visible: chip.starred || chipHover.hovered
                    x: parent.width - width - 8
                    y: (parent.height - height) / 2
                    width: 14
                    height: 14
                    lineWidth: 1.4
                    path: Icons.star
                    color: chip.starred ? Theme.accentInk : Theme.inkSoft
                    opacity: chip.starred ? 1 : 0.6
                    Accessible.ignored: true
                }
            }
        }
    }

    PlainLabel {
        visible: !root.away && root.shown.length === 0
        x: 16
        y: root.headHeight
        width: parent.width - 32
        height: root.bodyHeight
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: Theme.fontBody
        color: Theme.inkSoft
        text: root.query.length > 0 ? qsTr("No block matches \"%1\"").arg(search.text.trim())
                                    : qsTr("Star a block with F or the star on its chip to keep it here")
        Accessible.ignored: true
    }

    // A card dragged here is taken out of the rig.
    Rectangle {
        visible: root.removing
        anchors.fill: parent
        color: root.drag.refused ? Theme.dangerSurface : Qt.alpha(Theme.danger, 0.16)
        Accessible.ignored: true

        PlainLabel {
            anchors.centerIn: parent
            width: parent.width - 32
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.drag.message.length > 0 ? root.drag.message : qsTr("Drop to remove")
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.dangerInk
            Accessible.ignored: true
        }
    }
}
