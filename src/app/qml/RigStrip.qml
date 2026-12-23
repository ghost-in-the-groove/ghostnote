// SPDX-License-Identifier: AGPL-3.0-or-later
// Quick view. Section boundaries still drive insertion and dragging, but the
// visible row follows the signal rather than allocating space to empty sections.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Ghostnote.App

Item {
    id: root
    required property RigEditor editor
    property var portraits: ({})
    property bool inspecting: false
    signal inputRequested()
    signal effectsRequested()
    signal detailsRequested()
    signal boardRequested()

    readonly property int cardWidth: Math.max(104, Math.min(175, width * 0.106))
    readonly property int cardHeight: Math.max(38, Math.min(62, height * 0.32))
    readonly property int gap: Math.max(22, (width * 0.91 - 56 - editor.count * cardWidth) / (editor.count + 1))
    /// The block being dragged (its row), and where it was picked up.
    property int dragRow: -1
    property int dragSection: -1
    property int dragEntry: -1
    /// Where it would land: before entry `dropSlot` of section `dropSection`,
    /// the window's x of that place; -1 for none.
    property int dropSection: -1
    property int dropSlot: -1
    property real dropX: 0

    readonly property var sectionNames: [qsTr("Input"), qsTr("Pedals"), qsTr("Amp"), qsTr("Cabinet"),
        qsTr("After the amp")]

    /// The place nearest the window's `sceneX` where a card can land.
    function dragTo(sceneX: real) {
        let best = -1;
        let bestSection = -1;
        let bestSlot = -1;
        let bestX = 0;
        for (let s = 0; s < sections.count; ++s) {
            const section = sections.itemAt(s);
            const cards = section ? section.cards : null;
            if (!cards)
                continue;
            for (let i = 0; i <= cards.count; ++i) {
                const item = i < cards.count ? cards.itemAt(i) : cards.itemAt(cards.count - 1);
                if (!item)
                    continue;
                const x = item.mapToItem(null, i < cards.count ? -root.gap / 2
                                                                : item.width + root.gap / 2, 0).x;
                const d = Math.abs(sceneX - x);
                if (best < 0 || d < best) {
                    best = d;
                    bestSection = s;
                    bestSlot = i;
                    bestX = x;
                }
            }
            // A section with none: its place is where its cards would start.
            if (cards.count === 0) {
                const x = cards.mapToItem(null, 0, 0).x;
                const d = Math.abs(sceneX - x);
                if (best < 0 || d < best) {
                    best = d;
                    bestSection = s;
                    bestSlot = 0;
                    bestX = x;
                }
            }
        }
        dropSection = bestSection;
        dropSlot = bestSlot;
        dropX = bestX;
    }
    /// Whether dropping would move the card: not in front of itself or the
    /// place after it.
    readonly property bool dropMoves: dragRow >= 0 && dropSection >= 0
                                      && !(dropSection === dragSection
                                           && (dropSlot === dragEntry || dropSlot === dragEntry + 1))
    /// The dragged card goes where it was dropped: one move.
    function drop() {
        const row = dragRow;
        const where = dropSection;
        const slot = dropSlot;
        const moves = dropMoves;
        dragRow = -1;
        dropSection = -1;
        dropSlot = -1;
        if (row >= 0 && moves)
            editor.moveTo(row, where, slot);
    }
    /// Opens the menu of block `row` under `item`, or at the pointer for none.
    function openCardMenu(row: int, item: Item) {
        editor.current = row;
        cardMenuLoader.active = true;
        const menu = cardMenuLoader.item;
        menu.at = row;
        if (item)
            menu.popup(item, 0, item.height + 2);
        else
            menu.popup();
    }
    /// Opens the kinds section `section` offers under `item`.
    function openAddMenu(section: int, item: Item) {
        addMenuLoader.active = true;
        addMenuLoader.item.part = section;
        addMenuLoader.item.popup(item, 0, item.height + 2);
    }

    activeFocusOnTab: true
    Keys.onMenuPressed: parts.popup()
    Keys.onReturnPressed: parts.popup()
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Rig %1").arg(editor.rigName)

    component Jack: AbstractButton {
        id: jack
        width: 56
        height: root.cardHeight
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        background: Item {
            Image {
                anchors.centerIn: parent
                width: 32
                height: width
                source: "../rig/jack.png"
                mipmap: true
            }
        }
        contentItem: PlainLabel {
            topPadding: root.cardHeight / 2 + 20
            horizontalAlignment: Text.AlignHCenter
            text: jack.text
            color: jack.visualFocus || jack.hovered ? RigIcons.mint : RigIcons.silver
            font.pixelSize: 12
            font.bold: true
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }

    // The wheel scrolls the sections when they do not fit; presses go through
    // to the cards. Declared under them, so a knob takes the wheel first.
    MouseArea {
        anchors.fill: scroller
        acceptedButtons: Qt.NoButton
        onWheel: wheel => {
            const delta = wheel.angleDelta.x !== 0 ? wheel.angleDelta.x : wheel.angleDelta.y;
            const most = Math.max(0, scroller.contentWidth - scroller.width);
            scroller.contentX = Math.max(0, Math.min(most, scroller.contentX - delta / 2));
        }
    }

    Flickable {
        id: scroller

        objectName: "rigCards"
        anchors.fill: parent
        contentWidth: Math.max(width, lineUp.width + 24)
        contentHeight: height
        clip: true
        // Drags move cards; the wheel and the scroll bar scroll it.
        interactive: false
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.horizontal: Scroll {}

        Rectangle {
            x: lineUp.x + 28
            y: lineUp.y + root.cardHeight / 2 - 1
            width: Math.max(0, lineUp.width - 56)
            height: 2
            color: RigIcons.mint
        }

        Row {
            id: lineUp

            x: Math.max(12, (scroller.contentWidth - width) / 2)
            y: Math.max(6, (root.height - root.cardHeight) / 2 - (addButton.visible ? 15 : 8))
            spacing: root.gap

            Jack {
                objectName: "rigInput"
                text: qsTr("Input")
                onClicked: root.inputRequested()
            }

            Repeater {
                id: sections

                model: 5

                delegate: Item {
                    id: section

                    required property int index
                    readonly property RigStripModel entries: root.editor.section(index)
                    readonly property alias cards: cardRow
                    /// The section has nothing of what it is for (an amp, a cabinet).
                    readonly property bool vacant: entries.vacant

                    width: cardRow.implicitWidth
                    height: root.cardHeight

                    Row {
                        id: cardRow
                        spacing: root.gap

                        property alias count: items.count
                        function itemAt(at: int): Item {
                            return items.itemAt(at);
                        }

                        Repeater {
                            id: items

                            model: section.entries

                            delegate: Item {
                                id: entry

                                required property int index
                                required property int row
                                required property string type
                                required property string kind
                                required property string name
                                required property bool bypassed
                                required property int effectId
                                required property var paths
                                required property var routers

                                readonly property bool parallel: type === "paths"

                                width: parallel ? (loader.item ? loader.item.implicitWidth : 200)
                                                : root.cardWidth
                                height: parallel ? Math.max(root.cardHeight, root.height - (addButton.visible ? 32 : 18)) : root.cardHeight
                                y: (root.cardHeight - height) / 2

                                Loader {
                                    id: loader

                                    anchors.fill: parent
                                    sourceComponent: entry.parallel ? pathsComponent : cardComponent
                                }

                                Component {
                                    id: cardComponent

                                    RigQuickCard {
                                        editor: root.editor
                                        portraits: root.portraits
                                        row: entry.row
                                        kind: entry.kind
                                        name: entry.name
                                        bypassed: entry.bypassed
                                        block: entry.effectId
                                        opacity: root.dragRow === entry.row ? 0.45 : 1
                                        onMenuRequested: root.openCardMenu(entry.row, null)
                                        onDetailsRequested: root.detailsRequested()
                                        onDragBegan: {
                                            root.dragRow = entry.row;
                                            root.dragSection = section.index;
                                            root.dragEntry = entry.index;
                                            root.dropSection = section.index;
                                            root.dropSlot = entry.index;
                                        }
                                        onDragMoved: sceneX => root.dragTo(sceneX)
                                        onDragEnded: root.drop()
                                    }
                                }
                                Component {
                                    id: pathsComponent

                                    RigPathsCard {
                                        editor: root.editor
                                        paths: entry.paths
                                        routers: entry.routers
                                        tint: RigIcons.mint
                                        viewing: root.inspecting || root.editor.open >= 0
                                        portraits: root.portraits
                                        laneWidth: root.cardWidth
                                        onDetailsRequested: root.detailsRequested()
                                        onBoardRequested: root.boardRequested()
                                    }
                                }
                            }
                        }

                        RigTool {
                            id: vacancy
                            objectName: "rigVacancy"
                            visible: section.vacant
                            width: root.cardWidth
                            height: root.cardHeight
                            enabled: root.editor.ready && !root.editor.full
                            framed: true
                            path: section.index === 2 ? RigIcons.amp : RigIcons.cabinet
                            tip: section.index === 2 ? qsTr("Choose an amp") : qsTr("Choose a cabinet")
                            onClicked: root.openAddMenu(section.index, vacancy)
                        }
                    }
                }
            }
            Jack {
                objectName: "rigEffectsDoor"
                text: qsTr("Output")
                Accessible.name: qsTr("Open the effects of the track")
                onClicked: root.effectsRequested()
            }
        }

        Rectangle {
            visible: root.dropMoves
            x: scroller.contentItem.mapFromItem(null, root.dropX, 0).x - 1
            y: lineUp.y
            width: 2
            height: root.cardHeight
            color: RigIcons.amber
        }
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: point => {
            // A card handles its own menu, including cards on parallel paths.
            for (let s = 0; s < sections.count; ++s) {
                const cards = sections.itemAt(s).cards;
                for (let i = 0; i < cards.count; ++i) {
                    const entry = cards.itemAt(i);
                    if (entry && entry.contains(entry.mapFromItem(root, point.position)))
                        return;
                }
            }
            parts.popup();
        }
    }
    RigTool {
        id: addButton
        objectName: "rigAdd"
        x: root.width > 1100 ? 34 : 12
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 5
        height: 28
        visible: root.height >= 115
        framed: true
        selected: root.activeFocus
        path: Icons.plus
        text: qsTr("Block")
        tip: qsTr("Add a block")
        enabled: root.editor.ready && !root.editor.full
        onClicked: parts.popup()
        AppMenu {
            id: parts
            Instantiator {
                model: root.sectionNames
                delegate: AppMenuItem {
                    required property int index
                    required property string modelData
                    text: modelData
                    onTriggered: root.openAddMenu(index, addButton)
                }
                onObjectAdded: (index, object) => parts.insertItem(index, object)
                onObjectRemoved: (index, object) => parts.removeItem(object)
            }
        }
    }

    // The menus, made the first time one opens.
    Loader {
        id: addMenuLoader

        active: false
        // The kinds that belong in a section, to add one at its end.
        sourceComponent: AppMenu {
            id: addMenu

            /// The section it was opened for.
            property int part: 0

            objectName: "rigAddMenu"
            previewTitle: root.sectionNames[addMenu.part]
            previewIcon: Icons.rig

            Instantiator {
                model: root.editor.kindsOf(addMenu.part)

                delegate: AppMenuItem {
                    required property var modelData

                    text: modelData.name
                    previewTitle: modelData.name
                    previewDetail: addMenu.previewTitle
                    enabled: !root.editor.full
                    disabledReason: qsTr("A rig holds %n blocks at most.", "", root.editor.most)
                    onTriggered: root.editor.add(modelData.kind, addMenu.part)
                }
                onObjectAdded: (index, object) => addMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => addMenu.removeItem(object)
            }

            // A capture or a cabinet's response chosen from a file makes the
            // block with it, in one step (ADR-0441, section 7).
            AppMenuSeparator {
                visible: addMenu.part === 2 || addMenu.part === 3
            }
            AppMenuItem {
                objectName: "rigAddFromFile"
                shown: addMenu.part === 2 || addMenu.part === 3
                text: addMenu.part === 2 ? qsTr("Capture from a file...")
                                         : qsTr("Cabinet from a response file...")
                enabled: !root.editor.full
                disabledReason: qsTr("A rig holds %n blocks at most.", "", root.editor.most)
                onTriggered: {
                    fileDialog.part = addMenu.part;
                    fileDialog.open();
                }
            }
        }
    }
    FileDialog {
        id: fileDialog

        /// The section the file is for: 2 the amp's (a capture), 3 the cabinet's.
        property int part: 2

        title: part === 2 ? qsTr("Choose a capture") : qsTr("Choose an impulse response")
        nameFilters: part === 2 ? [qsTr("Captures (*.nam)"), qsTr("All files (*)")]
                                : [qsTr("Impulse responses (*.wav)"), qsTr("All files (*)")]
        onAccepted: root.editor.files.chooseNew(part, selectedFile)
    }
    Loader {
        id: cardMenuLoader

        active: false
        // What a card does: the same as Sound ▸ Rig for the current block.
        sourceComponent: AppMenu {
            id: cardMenu

            /// The block it was opened for.
            property int at: -1
            readonly property bool off: at >= 0 && at === root.editor.current
                                        && root.editor.currentBypassed

            objectName: "rigCardMenu"
            previewTitle: root.editor.currentName
            previewDetail: qsTr("Position %1 of %2").arg(at + 1).arg(root.editor.count)
            previewIcon: Icons.rig

            AppMenuItem {
                command: "rig.bypass"
                text: cardMenu.off ? qsTr("Turn on") : qsTr("Turn off")
                previewTitle: root.editor.currentName
                previewDetail: cardMenu.off ? qsTr("On") : qsTr("Bypassed")
                onTriggered: root.editor.setBypassed(cardMenu.at, !cardMenu.off)
            }
            AppMenuItem {
                command: "rig.moveEarlier"
                text: qsTr("Move earlier")
                previewTitle: root.editor.currentName
                previewDetail: qsTr("Position %1 of %2").arg(cardMenu.at).arg(root.editor.count)
                enabled: cardMenu.at > 0
                onTriggered: root.editor.move(cardMenu.at, cardMenu.at - 1)
            }
            AppMenuItem {
                command: "rig.moveLater"
                text: qsTr("Move later")
                previewTitle: root.editor.currentName
                previewDetail: qsTr("Position %1 of %2").arg(cardMenu.at + 2).arg(root.editor.count)
                enabled: cardMenu.at >= 0 && cardMenu.at < root.editor.count - 1
                onTriggered: root.editor.move(cardMenu.at, cardMenu.at + 1)
            }
            AppMenuSeparator {}
            AppMenuItem {
                command: "rig.remove"
                text: qsTr("Remove")
                previewTitle: root.editor.currentName
                previewDetail: text
                previewIcon: Icons.trash
                onTriggered: root.editor.remove(cardMenu.at)
            }
        }
    }
}
