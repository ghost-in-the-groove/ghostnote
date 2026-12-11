// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the lower panel's Effects tab shows it
// (ADR-0413): a card an effect, left to right in the order the sound goes
// through them, then a card that adds one. A card turns its effect off and on,
// moves where it is dragged to and has a menu; each of these is one undo step.
// "Open" on a card shows the effect's full view under the strip, which folds
// to a row of small cards while it is open. The meters of the chain's point
// and the master stand at its end, and a card of an effect that reduces the
// gain shows how much it takes off.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property EffectChainEditor editor
    /// The caret's track's name, for the sentence of an empty chain.
    property string trackName
    /// The window's meters; none, no meter shows.
    property MeterHub meters: null

    /// The point after the shown chain, as the meters name it: "track:2",
    /// "reverb", "delay" or "master"; empty without a track.
    readonly property string chainPoint: editor.chain !== "track" ? editor.chain
                                         : editor.track >= 0 ? "track:" + editor.track : ""
    /// The meters stand at the strip's end while it is tall enough for them.
    readonly property bool metering: meters !== null && height >= 64
    /// What the meters and the room before them take of the strip's width.
    readonly property real meterRoom: metering ? meterLoader.width + 12 : 0

    /// A full view is open: the strip is a row of small cards over it.
    readonly property bool viewing: editor.open >= 0
    /// The track's hue, or the accent on a bus.
    readonly property color tint: editor.track >= 0 ? Theme.trackHue(editor.track) : Theme.accent
    /// The strip's room for a card, from its own height, not the list's, which
    /// follows it.
    readonly property int cardRoom: height - 10 - 12
    /// The card with its macros: four knobs along it and a row under them.
    readonly property int faceWidth: 232
    readonly property int faceHeight: 128
    /// The cards grow into their faces (ADR-0413) while the strip is tall
    /// enough and every card, with the one that adds, fits along it; with
    /// many effects they stay small. Not while a full view is open, which
    /// shows the macros itself.
    readonly property bool faces: !viewing && cardRoom >= faceHeight
                                  && (editor.count + 1) * (faceWidth + gap) - gap <= cards.width
    readonly property int cardWidth: viewing ? 136 : faces ? faceWidth : 168
    readonly property int cardHeight: viewing ? 40 : Math.min(cardRoom, faces ? faceHeight : 104)
    /// The room between two cards, where the line from one to the next runs.
    readonly property int gap: 20
    readonly property int pitch: cardWidth + gap
    /// The card being dragged; -1 for none.
    property int dragFrom: -1
    /// Where the dragged card would go: before card `dropSlot`, or after the
    /// last for `editor.count`.
    property int dropSlot: -1

    /// The place a drag at `sceneX` (in the window) points to: the gap nearest
    /// it.
    function slotAt(sceneX: real): int {
        const x = cards.contentItem.mapFromItem(null, sceneX, 0).x;
        return Math.max(0, Math.min(editor.count, Math.round((x + gap / 2) / pitch)));
    }
    /// Opens the menu of card `at` under `item`, or at the pointer for none.
    function openCardMenu(at: int, item: Item) {
        editor.current = at;
        cardMenuLoader.active = true;
        const menu = cardMenuLoader.item;
        menu.at = at;
        if (item)
            menu.popup(item, 0, item.height + 2);
        else
            menu.popup();
    }
    /// Opens the kinds to add under `item`.
    function openAddMenu(item: Item) {
        addMenuLoader.active = true;
        addMenuLoader.item.popup(item, 0, item.height + 2);
    }
    /// The dragged card goes where it was dropped: one move.
    function drop() {
        const from = dragFrom;
        const to = dropSlot > from ? dropSlot - 1 : dropSlot;
        dragFrom = -1;
        dropSlot = -1;
        if (from >= 0 && to >= 0 && to !== from)
            editor.move(from, to);
    }

    Accessible.role: Accessible.List
    Accessible.name: qsTr("Effects")

    // The wheel scrolls the cards when they do not fit; presses go through
    // to them. Declared under the cards, so a knob on one takes the wheel
    // first and only the turns nothing on a card takes come here.
    MouseArea {
        anchors.fill: cards
        acceptedButtons: Qt.NoButton
        onWheel: wheel => {
            const delta = wheel.angleDelta.x !== 0 ? wheel.angleDelta.x : wheel.angleDelta.y;
            const most = Math.max(0, cards.contentWidth - cards.width);
            cards.contentX = Math.max(0, Math.min(most, cards.contentX - delta / 2));
        }
    }

    ListView {
        id: cards

        objectName: "effectCards"
        x: 10
        y: root.viewing ? 6 : 10
        width: parent.width - 20 - root.meterRoom
        height: root.viewing ? root.cardHeight + 6 : parent.height - y
        orientation: ListView.Horizontal
        spacing: root.gap
        clip: true
        // Drags move cards, not the list; the wheel and the scroll bar scroll
        // it when the cards do not fit.
        interactive: false
        model: root.editor

        ScrollBar.horizontal: Scroll {}

        delegate: Rectangle {
            id: card

            objectName: "effectCard"

            required property int index
            required property string kind
            required property string name
            required property bool bypassed
            required property bool moves
            required property bool audible

            required property int effectId
            required property var macros

            readonly property bool current: root.editor.current === index
            readonly property bool opened: root.editor.openId === effectId

            function openMenu() {
                root.openCardMenu(card.index, moreButton);
            }

            width: root.cardWidth
            height: root.cardHeight
            radius: Theme.radiusCard
            color: card.current ? Theme.accentWash : Theme.surface
            border.width: card.activeFocus || card.opened ? 2 : 1
            border.color: card.activeFocus ? Theme.accentInk
                                           : card.opened ? root.tint
                                           : card.current ? Qt.alpha(Theme.accentInk, 0.55)
                                                          : Theme.line
            opacity: root.dragFrom === card.index ? 0.45 : 1
            // Tab reaches each card: Space chooses it, the menu key opens its
            // menu (ADR-0235).
            activeFocusOnTab: true
            Keys.onSpacePressed: root.editor.current = card.index
            Keys.onReturnPressed: root.editor.current = card.index
            Keys.onEnterPressed: root.editor.current = card.index
            Keys.onMenuPressed: card.openMenu()
            Keys.onPressed: event => {
                if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
                    card.openMenu();
                    event.accepted = true;
                }
            }
            Accessible.role: Accessible.ListItem
            Accessible.name: card.bypassed ? qsTr("%1, effect %2 of %3, off").arg(card.name)
                                             .arg(card.index + 1).arg(root.editor.count)
                                           : qsTr("%1, effect %2 of %3").arg(card.name)
                                             .arg(card.index + 1).arg(root.editor.count)
            Accessible.selected: card.current

            // The line the sound takes from the card before.
            Rectangle {
                visible: card.index > 0
                x: -root.gap
                y: 20
                width: root.gap
                height: 1
                color: Theme.faint
            }

            // While a view is open, a card chosen shows its own.
            TapHandler {
                onTapped: {
                    root.editor.current = card.index;
                    if (root.viewing)
                        root.editor.openId = card.effectId;
                }
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: root.openCardMenu(card.index, null)
            }
            DragHandler {
                target: null
                yAxis.enabled: false
                cursorShape: active ? Qt.ClosedHandCursor : Qt.ArrowCursor
                onActiveChanged: {
                    if (active) {
                        root.editor.current = card.index;
                        root.dragFrom = card.index;
                        root.dropSlot = card.index;
                    } else {
                        root.drop();
                    }
                }
                onCentroidChanged: {
                    if (active)
                        root.dropSlot = root.slotAt(centroid.scenePosition.x);
                }
            }

            IconButton {
                objectName: "effectPower"
                x: 4
                y: 4
                implicitWidth: 32
                implicitHeight: 32
                iconPath: Icons.power
                checked: !card.bypassed
                tip: card.bypassed ? qsTr("Turn %1 on").arg(card.name)
                                   : qsTr("Turn %1 off").arg(card.name)
                onClicked: {
                    root.editor.current = card.index;
                    root.editor.setBypassed(card.index, !card.bypassed);
                }
            }
            PlainLabel {
                x: 40
                width: card.width - 40 - (root.viewing ? 4 : 36)
                y: 4
                height: 32
                verticalAlignment: Text.AlignVCenter
                text: card.name
                elide: Text.ElideRight
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: card.bypassed ? Theme.inkSoft : Theme.ink
            }
            IconButton {
                id: moreButton

                objectName: "effectMore"
                visible: !root.viewing
                x: card.width - width - 4
                y: 4
                implicitWidth: 32
                implicitHeight: 32
                iconPath: Icons.more
                tip: qsTr("%1 menu").arg(card.name)
                onClicked: card.openMenu()
            }
            // The macros: up to four knobs, each moving several parameters
            // (ADR-0417); made only while the cards have room for them.
            MacroKnobs {
                objectName: "effectMacros"
                x: 8
                y: 42
                editor: root.editor
                macros: root.faces ? card.macros : []
                tint: root.tint
                opacity: card.bypassed ? 0.55 : 1
            }
            // What a compressor, a limiter or a multiband takes off, band by
            // band, read from the chain's point (ADR-0413).
            ReductionMeter {
                id: reduction

                objectName: "effectReduction"
                visible: root.metering
                         && (card.kind === "compressor" || card.kind === "limiter"
                             || card.kind === "multiband")
                x: 40
                y: Math.min(36, card.height - height - 2)
                width: card.width - 48
                height: card.kind === "multiband" ? 5 : 3
                hub: root.meters
                point: root.chainPoint
                effectId: card.effectId
                colour: card.bypassed ? Theme.faint : root.tint
                track: Qt.alpha(Theme.ink, 0.08)
                hot: Theme.danger
                Accessible.role: Accessible.Indicator
                Accessible.name: qsTr("%1 takes off %2 dB").arg(card.name)
                                 .arg(reduction.reduction.toFixed(1))
            }
            // What the card cannot show yet, in a word.
            PlainLabel {
                visible: !root.viewing
                x: root.faces ? 30 : 12
                y: root.faces ? card.height - height - 6 : 44
                width: card.width - (root.faces ? 30 + 70 : 24)
                wrapMode: Text.Wrap
                maximumLineCount: root.faces ? 1 : 2
                elide: Text.ElideRight
                text: card.bypassed ? qsTr("Off: the sound goes past it")
                                    : !card.audible ? qsTr("Changes nothing yet")
                                                    : card.moves ? qsTr("Changes during the song")
                                                                 : ""
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            PlainLabel {
                x: 12
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 6
                visible: !root.viewing
                text: card.index + 1
                font.pixelSize: Theme.fontCaption
                color: Theme.faint
                Accessible.ignored: true
            }
            // The door to its full view (ADR-0413).
            TextButton {
                objectName: "effectOpen"
                visible: !root.viewing
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 4
                implicitHeight: 24
                text: qsTr("Open")
                Accessible.name: qsTr("Open %1").arg(card.name)
                onClicked: {
                    root.editor.current = card.index;
                    root.editor.openId = card.effectId;
                }
            }
        }

        // The card that adds an effect, after the last; with none, the
        // sentence that says what the strip is for.
        footer: Item {
            width: (root.editor.count > 0 ? root.gap : 0) + root.cardWidth
                   + (root.editor.count === 0 ? emptyLine.width + 16 : 0)
            height: cards.height

            AbstractButton {
                id: addCard

                objectName: "effectAdd"
                x: root.editor.count > 0 ? root.gap : 0
                width: root.cardWidth
                height: root.cardHeight
                enabled: root.editor.ready && !root.editor.full
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                text: qsTr("Add effect")
                Accessible.role: Accessible.Button
                Accessible.name: text
                onClicked: root.openAddMenu(addCard)

                background: Rectangle {
                    radius: Theme.radiusCard
                    color: addCard.down || (addMenuLoader.item?.opened ?? false)
                           ? Theme.pressed : addCard.hovered ? Theme.hover : "transparent"
                    border.width: addCard.visualFocus ? 2 : 1
                    border.color: addCard.visualFocus ? Theme.accentInk : Theme.line
                }
                contentItem: Item {
                    opacity: addCard.enabled ? 1 : 0.5

                    Column {
                        anchors.centerIn: parent
                        spacing: 4

                        Icon {
                            visible: !root.viewing
                            anchors.horizontalCenter: parent.horizontalCenter
                            path: Icons.plus
                            color: Theme.accentInk
                        }
                        PlainLabel {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: root.editor.full ? qsTr("%n effects at most", "", root.editor.most)
                                                   : addCard.text
                            font.pixelSize: Theme.fontSmall
                            color: root.editor.full ? Theme.inkSoft : Theme.accentInk
                        }
                    }
                }
            }

            PlainLabel {
                id: emptyLine

                objectName: "effectsEmpty"
                visible: root.editor.count === 0
                x: addCard.x + addCard.width + 16
                y: (addCard.height - height) / 2
                width: Math.min(440, Math.max(200, cards.width - root.cardWidth - 16))
                wrapMode: Text.Wrap
                text: {
                    if (!root.editor.ready)
                        return qsTr("Put the caret on a track to see the effects its sound goes through.");
                    switch (root.editor.chain) {
                    case "reverb":
                        return qsTr("No effects on the reverb bus yet. What the tracks send to it goes through its effects from left to right.");
                    case "delay":
                        return qsTr("No effects on the delay bus yet. What the tracks send to it goes through its effects from left to right.");
                    case "master":
                        return qsTr("No effects on the master yet. The whole mix goes through its effects from left to right.");
                    default:
                        return qsTr("No effects on %1 yet. Add one to shape how it sounds: its sound goes through them from left to right.")
                               .arg(root.trackName);
                    }
                }
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
        }

        // Where the dragged card would land.
        Rectangle {
            parent: cards.contentItem
            visible: root.dragFrom >= 0 && root.dropSlot !== root.dragFrom
                     && root.dropSlot !== root.dragFrom + 1
            x: root.dropSlot * root.pitch - root.gap / 2 - 1
            y: 0
            width: 2
            height: root.cardHeight
            radius: 1
            color: Theme.accentInk
        }
    }

    // The meters at the strip's end, beside the cards and an open view.
    Loader {
        id: meterLoader

        objectName: "effectMetersLoader"
        x: parent.width - width - 10
        y: 6
        height: Math.max(0, parent.height - 12)
        active: root.meters !== null
        visible: root.metering
        sourceComponent: MeterStrip {
            objectName: "effectMeters"
            hub: root.meters
            point: root.chainPoint
            pointName: root.editor.chain === "reverb" ? qsTr("Reverb")
                       : root.editor.chain === "delay" ? qsTr("Delay") : root.trackName
            tint: root.tint
        }
    }

    // The open effect's full view, under the strip; made only while open.
    Loader {
        objectName: "effectViewLoader"
        y: cards.y + cards.height + 4
        width: parent.width - root.meterRoom
        height: Math.max(0, parent.height - y)
        active: root.viewing
        visible: active
        sourceComponent: EffectView {
            objectName: "effectView"
            editor: root.editor
            tint: root.tint
            meters: root.meters
            chainPoint: root.chainPoint
        }
    }

    // The menus, made the first time one opens: most strips never open
    // them.
    Loader {
        id: addMenuLoader

        active: false
        // The kinds an effect can be, to add one at the end of the chain.
        sourceComponent: AppMenu {
            id: addMenu

            objectName: "effectAddMenu"

            Instantiator {
                model: root.editor.kinds

                delegate: AppMenuItem {
                    required property var modelData

                    text: modelData.name
                    onTriggered: root.editor.add(modelData.kind)
                }
                onObjectAdded: (index, object) => addMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => addMenu.removeItem(object)
            }
        }
    }
    Loader {
        id: cardMenuLoader

        active: false
        // What a card does: the same as Sound ▸ Effects for the current
        // effect.
        sourceComponent: AppMenu {
            id: cardMenu

            /// The card it was opened for.
            property int at: -1
            readonly property bool off: at >= 0 && at === root.editor.current
                                        && root.editor.currentBypassed

            objectName: "effectCardMenu"

            AppMenuItem {
                command: "effects.bypass"
                text: cardMenu.off ? qsTr("Turn on") : qsTr("Turn off")
                onTriggered: root.editor.setBypassed(cardMenu.at, !cardMenu.off)
            }
            AppMenuItem {
                command: "effects.moveEarlier"
                text: qsTr("Move earlier")
                enabled: cardMenu.at > 0
                onTriggered: root.editor.move(cardMenu.at, cardMenu.at - 1)
            }
            AppMenuItem {
                command: "effects.moveLater"
                text: qsTr("Move later")
                enabled: cardMenu.at >= 0 && cardMenu.at < root.editor.count - 1
                onTriggered: root.editor.move(cardMenu.at, cardMenu.at + 1)
            }
            AppMenuSeparator {}
            AppMenuItem {
                command: "effects.remove"
                text: qsTr("Remove")
                onTriggered: root.editor.remove(cardMenu.at)
            }
        }
    }
}
