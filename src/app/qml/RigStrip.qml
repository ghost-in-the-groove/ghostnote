// SPDX-License-Identifier: AGPL-3.0-or-later
// The quick view of a rig as the lower panel's Rig tab shows it (ADR-0441,
// section 3): its blocks as cards in a fixed order of sections, Input, Pedals,
// Amp, Cabinet and After the amp, wherever each stands in the rig. A card turns
// its block off and on, is dragged to where it should stand, opens a menu and
// has "Open", which shows the block's full view under the strip; the strip then
// folds to small cards. A stretch where the sound runs along several paths is
// one wider card. Each section ends with "+", and the strip ends with a door to
// the Effects. Every edit is one undo step; the knobs are heard while turned.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Ghostnote.App

Item {
    id: root

    required property RigEditor editor
    /// The window's meters; none, no meter shows.
    property MeterHub meters: null

    /// The player asks for the track's chain of effects, or for the board of
    /// the rig.
    signal effectsRequested()
    signal boardRequested()

    /// A full view is open: the strip is a row of small cards over it.
    readonly property bool viewing: editor.open >= 0
    /// The track's hue.
    readonly property color tint: editor.track >= 0 ? Theme.trackHue(editor.track) : Theme.accent
    /// The height a section's name takes above its cards.
    readonly property int labelHeight: 20
    /// The strip's room for a card, from its own height, not the list's, which
    /// follows it.
    readonly property int cardRoom: height - 10 - 12 - labelHeight
    /// The card with its macros: four knobs along it and a row under them.
    readonly property int faceWidth: 232
    readonly property int faceHeight: 132
    /// The cards grow into their faces (ADR-0413) while the strip is tall
    /// enough, however many they are: the strip scrolls. Not while a full view
    /// is open, which shows the macros itself.
    readonly property bool faces: !viewing && cardRoom >= faceHeight
    readonly property int cardWidth: viewing ? 136 : faces ? faceWidth : 168
    readonly property int cardHeight: viewing ? 40 : Math.min(cardRoom, faces ? faceHeight : 104)
    /// The room between two cards, where the line from one to the next runs.
    readonly property int gap: 20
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

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Rig %1").arg(editor.rigName)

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
        x: 10
        y: root.viewing ? 4 : 10
        width: parent.width - 20
        height: root.labelHeight + root.cardHeight + 12
        contentWidth: lineUp.width
        contentHeight: height
        clip: true
        // Drags move cards; the wheel and the scroll bar scroll it.
        interactive: false
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.horizontal: Scroll {}

        Row {
            id: lineUp

            spacing: 28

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

                    width: Math.max(title.implicitWidth, cardRow.width)
                    height: root.labelHeight + root.cardHeight

                    PlainLabel {
                        id: title

                        objectName: "rigSectionName"
                        text: root.sectionNames[section.index]
                        height: root.labelHeight
                        font.pixelSize: Theme.fontCaption
                        font.weight: Font.DemiBold
                        color: Theme.inkSoft
                    }

                    Row {
                        id: cardRow

                        y: root.labelHeight
                        spacing: root.gap

                        property alias count: items.count
                        function itemAt(at: int): Item {
                            return items.itemAt(at);
                        }

                        // The trim, which the rig adds to the level coming
                        // into it: a knob, whole-rig whatever snapshot shows.
                        Item {
                            visible: section.index === 0
                            width: visible ? trim.implicitWidth : 0
                            height: root.cardHeight

                            Knob {
                                id: trim

                                objectName: "rigTrim"
                                anchors.verticalCenter: parent.verticalCenter
                                compact: root.viewing
                                editor: root.editor
                                parameter: root.editor.trimKnob
                                value: root.editor.trimKnob.position ?? 0
                                tint: root.tint
                            }
                        }

                        // The level that arrives at the rig and its clip light, and what
                        // the rig costs; greyed with its reason when the instrument does not
                        // reach the level the amp was made for.
                        Item {
                            objectName: "rigLevel"
                            visible: section.index === 0 && !root.viewing && root.editor.costs.wanted
                                     && (root.editor.costs.levelText.length > 0
                                         || root.editor.costs.rigText.length > 0
                                         || root.editor.costs.inputClipped)
                            width: visible ? 150 : 0
                            height: root.cardHeight

                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width
                                spacing: 2

                                Row {
                                    spacing: 2

                                    PlainLabel {
                                        objectName: "rigLevelText"
                                        visible: text.length > 0
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: root.editor.costs.levelText
                                        font.pixelSize: Theme.fontCaption
                                        color: root.editor.costs.levelWhy.length > 0 ? Theme.inkSoft
                                                                                     : Theme.ink

                                        HoverHandler {
                                            id: levelHover
                                        }
                                        ToolTip.visible: levelHover.hovered
                                                         && root.editor.costs.levelTip.length > 0
                                        ToolTip.delay: Theme.tipDelay
                                        ToolTip.text: root.editor.costs.levelTip
                                    }
                                    ClipLight {
                                        objectName: "rigInputClip"
                                        visible: root.editor.costs.revision >= 0
                                                 && root.editor.costs.inputClipped
                                        anchors.verticalCenter: parent.verticalCenter
                                        tip: root.editor.costs.clipTipOf(0)
                                        onCleared: root.editor.costs.clearClip(0)
                                    }
                                }
                                PlainLabel {
                                    id: levelWhyLabel

                                    objectName: "rigLevelWhy"
                                    visible: text.length > 0
                                    width: parent.width
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 3
                                    elide: Text.ElideRight
                                    text: root.editor.costs.levelWhy
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.dangerInk

                                    HoverHandler {
                                        id: levelWhyHover
                                    }
                                    ToolTip.visible: levelWhyHover.hovered && levelWhyLabel.truncated
                                    ToolTip.delay: Theme.tipDelay
                                    ToolTip.text: levelWhyLabel.text
                                }
                                PlainLabel {
                                    objectName: "rigCostText"
                                    visible: text.length > 0
                                    text: root.editor.costs.rigText.length > 0
                                          ? qsTr("Rig: %1").arg(root.editor.costs.rigText) : ""
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.inkSoft
                                }
                            }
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
                                required property bool moves
                                required property bool audible
                                required property int effectId
                                required property int macroCount
                                required property var macros
                                required property var paths
                                required property var routers

                                readonly property bool parallel: type === "paths"

                                width: parallel ? (loader.item ? loader.item.implicitWidth : 200)
                                                : root.cardWidth
                                height: root.cardHeight

                                Loader {
                                    id: loader

                                    anchors.fill: parent
                                    sourceComponent: entry.parallel ? pathsComponent : cardComponent
                                }

                                Component {
                                    id: cardComponent

                                    EffectCard {
                                        editor: root.editor
                                        index: entry.index
                                        row: entry.row
                                        kind: entry.kind
                                        name: entry.name
                                        bypassed: entry.bypassed
                                        moves: entry.moves
                                        audible: entry.audible
                                        effectId: entry.effectId
                                        macros: entry.macros
                                        missingName: root.editor.files.missingNames[String(entry.effectId)] ?? ""
                                        viewing: root.viewing
                                        faces: root.faces
                                        tint: root.tint
                                        gap: root.gap
                                        dimmed: root.dragRow === entry.row
                                        costText: root.editor.costs.revision >= 0
                                                  ? root.editor.costs.textOf(entry.effectId) : ""
                                        costTip: root.editor.costs.revision >= 0
                                                 ? root.editor.costs.tipOf(entry.effectId) : ""
                                        clipped: root.editor.costs.revision >= 0
                                                 && root.editor.costs.clippedOf(entry.effectId)
                                        clipTip: root.editor.costs.clipTipOf(entry.effectId)
                                        onClipCleared: root.editor.costs.clearClip(entry.effectId)

                                        onMenuRequested: anchor => root.openCardMenu(entry.row, anchor)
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
                                        tint: root.tint
                                        viewing: root.viewing
                                        onBoardRequested: root.boardRequested()
                                    }
                                }
                            }
                        }

                        // What the section is for, when the rig has none:
                        // clicking it offers the kinds that belong.
                        AbstractButton {
                            id: vacancy

                            objectName: "rigVacancy"
                            visible: section.vacant
                            width: visible ? root.cardWidth : 0
                            height: root.cardHeight
                            enabled: root.editor.ready && !root.editor.full
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            text: section.index === 2 ? qsTr("Choose an amp") : qsTr("Choose a cabinet")
                            Accessible.role: Accessible.Button
                            Accessible.name: text
                            onClicked: root.openAddMenu(section.index, vacancy)

                            background: Rectangle {
                                radius: Theme.radiusCard
                                color: vacancy.down ? Theme.pressed : vacancy.hovered ? Theme.hover
                                                                                      : "transparent"
                                border.width: vacancy.visualFocus ? 2 : 1
                                border.color: vacancy.visualFocus ? Theme.accentInk : Theme.line
                            }
                            contentItem: Item {
                                opacity: vacancy.enabled ? 1 : 0.5

                                Column {
                                    anchors.centerIn: parent
                                    width: parent.width - 20
                                    spacing: 4

                                    Icon {
                                        visible: !root.viewing
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        path: Icons.plus
                                        color: Theme.accentInk
                                    }
                                    PlainLabel {
                                        width: parent.width
                                        horizontalAlignment: Text.AlignHCenter
                                        text: vacancy.text
                                        font.pixelSize: Theme.fontSmall
                                        color: Theme.accentInk
                                    }
                                    PlainLabel {
                                        visible: !root.viewing
                                        width: parent.width
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        maximumLineCount: 2
                                        elide: Text.ElideRight
                                        text: section.index === 2
                                              ? qsTr("It gives the rig its tone and its gain.")
                                              : qsTr("It turns the amp's sound into a speaker's.")
                                        font.pixelSize: Theme.fontCaption
                                        color: Theme.inkSoft
                                    }
                                }
                            }
                        }

                        // The "+" that ends the section.
                        IconButton {
                            id: addButton

                            objectName: "rigAdd"
                            visible: !section.vacant
                            width: visible ? implicitWidth : 0
                            y: 0
                            iconPath: Icons.plus
                            enabled: root.editor.ready && !root.editor.full
                            tip: qsTr("Add a block to %1").arg(root.sectionNames[section.index])
                            onClicked: root.openAddMenu(section.index, addButton)
                        }
                    }
                }
            }

            // The door to the track's chain of effects.
            AbstractButton {
                id: effectsDoor

                objectName: "rigEffectsDoor"
                y: root.labelHeight
                width: 120
                height: Math.min(root.cardHeight, 56)
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                text: qsTr("Effects")
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Open the effects of the track")
                onClicked: root.effectsRequested()

                background: Rectangle {
                    radius: Theme.radiusCard
                    color: effectsDoor.down ? Theme.pressed : effectsDoor.hovered ? Theme.hover
                                                                                  : "transparent"
                    border.width: effectsDoor.visualFocus ? 2 : 1
                    border.color: effectsDoor.visualFocus ? Theme.accentInk : Theme.line
                }
                contentItem: Row {
                    spacing: 6

                    Item {
                        width: (effectsDoor.width - label.implicitWidth - 22 - 6) / 2
                        height: 1
                    }
                    PlainLabel {
                        id: label

                        anchors.verticalCenter: parent.verticalCenter
                        text: effectsDoor.text
                        font.pixelSize: Theme.fontBody
                        color: Theme.accentInk
                    }
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16
                        height: 16
                        path: Icons.chevronRight
                        color: Theme.accentInk
                    }
                }
            }
        }

        // Where the dragged card would land.
        Rectangle {
            parent: lineUp
            visible: root.dropMoves
            x: lineUp.mapFromItem(null, root.dropX, 0).x - 1
            y: root.labelHeight
            width: 2
            height: root.cardHeight
            radius: 1
            color: Theme.accentInk
        }
    }

    // The open block's full view, under the strip; made only while open.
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
            meters: root.meters
            tint: root.tint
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
