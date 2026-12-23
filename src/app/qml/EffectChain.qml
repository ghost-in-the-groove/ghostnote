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
    /// The name of the guitar rig the shown chain's track has, for the door
    /// to the Rig tab at the chain's end; empty for none (ADR-0441).
    property string rigName
    /// The player asks for the Rig tab.
    signal rigRequested()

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
    /// The row at the strip's top that sets how much of the caret's track goes
    /// to a bus whose chain shows: its height, 0 on any other chain.
    readonly property int sendRow: sends.onBus ? 30 : 0
    /// The strip's room for a card, from its own height, not the list's, which
    /// follows it.
    readonly property int cardRoom: height - 10 - 12 - sendRow
    /// The card with its macros: four knobs along it and a row under them.
    readonly property int faceWidth: 232
    readonly property int faceHeight: 132
    /// The cards grow into their faces (ADR-0413) while the strip is tall
    /// enough and every card, with the one that adds, fits along it; with
    /// many effects they stay small. Not while a full view is open, which
    /// shows the macros itself.
    readonly property bool faces: !viewing && cardRoom >= faceHeight
                                  && (editor.count + 1) * (faceWidth + gap) - gap <= cards.width
    readonly property int cardWidth: viewing ? 136 : faces ? faceWidth : 168
    /// With no effects, the sentence goes under the card that adds one when the
    /// strip is too narrow to read it beside, and tall enough for it.
    readonly property bool emptyBelow: editor.count === 0 && cards.width - cardWidth - 16 < 260
                                       && cards.height - cardHeight >= 56
    /// The chain presets' button beside the card that adds an effect, rather
    /// than under the sentence of an empty chain.
    readonly property bool chainBesideCard: editor.count > 0 || emptyBelow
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

    // How much of the caret's track the bus shown receives: its send, a door
    // of the track's card in the song panel opens it (ADR-0451).
    TrackCardReader {
        id: reader

        objectName: "effectsSendReader"
        document: root.editor.document
        track: root.editor.document ? root.editor.document.caretTrack : -1
        active: sends.onBus && root.visible
    }
    Row {
        id: sends

        readonly property bool onBus: root.editor.ready
                                      && (root.editor.chain === "reverb" || root.editor.chain === "delay")
        readonly property real sent: root.editor.chain === "reverb" ? reader.reverbSend : reader.delaySend

        objectName: "effectsSend"
        x: 10
        y: 4
        width: parent.width - 20 - root.meterRoom
        height: 24
        visible: onBus
        spacing: 8

        PlainLabel {
            id: sendLabel

            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, Math.max(0, sends.width - sendFader.width - sendValue.width - 2 * sends.spacing))
            text: root.editor.chain === "reverb" ? qsTr("%1 sends to the reverb").arg(root.trackName)
                                                 : qsTr("%1 sends to the delay").arg(root.trackName)
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            elide: Text.ElideRight
            Accessible.ignored: true
        }
        // The send is the track's mix (ChannelMix); held while the caret
        // moves to another track, letting go keeps nothing.
        ChannelMix {
            id: busSend

            document: root.editor.document
            channel: reader.track
            onRebound: sendFader.stale = sendFader.pressed
        }
        Fader {
            id: sendFader

            property bool stale: false

            objectName: "effectsSendFader"
            anchors.verticalCenter: parent.verticalCenter
            width: 140
            tint: root.tint
            from: 0
            to: 1
            value: sends.sent
            tip: (root.editor.chain === "reverb" ? qsTr("Reverb send of %1: %2 %")
                                                 : qsTr("Delay send of %1: %2 %"))
                 .arg(root.trackName).arg(Math.round(value * 100))
            onReleased: {
                if (!stale)
                    busSend.commit(root.editor.chain, value);
                else
                    value = Qt.binding(() => sends.sent);
                stale = false;
            }
            HeldDrag {
                held: sendFader.pressed && !sendFader.stale
                history: root.editor
                onEscaped: sendFader.stale = true
                onStepping: sendFader.stale = true
            }
        }
        PlainLabel {
            id: sendValue

            anchors.verticalCenter: parent.verticalCenter
            width: 40
            text: qsTr("%1 %").arg(Math.round(sends.sent * 100))
            font: Theme.figuresSmall
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }

    ListView {
        id: cards

        objectName: "effectCards"
        x: 10
        y: (root.viewing ? 6 : 10) + root.sendRow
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

        delegate: EffectCard {
            editor: root.editor
            width: root.cardWidth
            height: root.cardHeight
            viewing: root.viewing
            faces: root.faces
            tint: root.tint
            gap: root.gap
            dimmed: root.dragFrom === index
            meters: root.meters
            metering: root.metering
            chainPoint: root.chainPoint

            onMenuRequested: anchor => root.openCardMenu(index, anchor)
            onDragBegan: {
                root.dragFrom = index;
                root.dropSlot = index;
            }
            onDragMoved: sceneX => root.dropSlot = root.slotAt(sceneX)
            onDragEnded: root.drop()
        }

        // The card that adds an effect, after the last; with none, the
        // sentence that says what the strip is for.
        footer: Item {
            width: (root.editor.count > 0 ? root.gap : 0) + root.cardWidth
                   + (root.editor.count === 0 && !root.emptyBelow ? emptyLine.width + 16 : 0)
                   + (chainPresets.visible && root.chainBesideCard ? chainPresets.width + root.gap : 0)
                   + (rigDoor.visible ? rigDoor.width + (root.editor.count > 0 ? root.gap : 16) : 0)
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

            // The presets of whole chains (ADR-0457): after the card that adds
            // an effect, or under the sentence of an empty chain beside it.
            TextButton {
                id: chainPresets

                objectName: "effectChainPresets"
                visible: root.editor.ready && !root.viewing
                x: root.chainBesideCard ? addCard.x + addCard.width + root.gap : emptyLine.x
                y: root.chainBesideCard ? (addCard.height - height) / 2
                                        : emptyLine.y + emptyLine.height + 8
                implicitHeight: Theme.toolSmall
                iconPath: Icons.chevronDown
                text: qsTr("Chain presets")
                Accessible.name: qsTr("Presets of the whole chain")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("Choose a whole chain of effects, or save this one")
                onClicked: chainPresetPopup.opened ? chainPresetPopup.close()
                                                   : chainPresetPopup.open()

                EffectPresetPopup {
                    id: chainPresetPopup

                    objectName: "chainPresetPopup"
                    y: chainPresets.height + 2
                    chainEditor: root.editor
                }
            }

            // The door to the guitar rig the track's sound goes through
            // before this chain.
            AbstractButton {
                id: rigDoor

                objectName: "effectsRigDoor"
                visible: root.rigName.length > 0 && !root.viewing
                x: root.editor.count === 0 && !root.emptyBelow
                   ? emptyLine.x + emptyLine.width + 16
                   : (chainPresets.visible && root.chainBesideCard ? chainPresets.x + chainPresets.width
                                                                   : addCard.x + addCard.width)
                     + root.gap
                width: Math.max(120, doorLabel.implicitWidth + 40)
                height: Math.min(root.cardHeight, 56)
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                text: qsTr("Rig: %1").arg(root.rigName)
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Open the guitar rig %1").arg(root.rigName)
                onClicked: root.rigRequested()

                background: Rectangle {
                    radius: Theme.radiusCard
                    color: rigDoor.down ? Theme.pressed : rigDoor.hovered ? Theme.hover : "transparent"
                    border.width: rigDoor.visualFocus ? 2 : 1
                    border.color: rigDoor.visualFocus ? Theme.accentInk : Theme.line
                }
                contentItem: Row {
                    spacing: 6

                    Item {
                        width: Math.max(0, (rigDoor.width - doorLabel.implicitWidth - 22) / 2)
                        height: 1
                    }
                    PlainLabel {
                        id: doorLabel

                        anchors.verticalCenter: parent.verticalCenter
                        text: rigDoor.text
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

            PlainLabel {
                id: emptyLine

                objectName: "effectsEmpty"
                visible: root.editor.count === 0
                x: root.emptyBelow ? 0 : addCard.x + addCard.width + 16
                y: root.emptyBelow ? addCard.height + 10 : (addCard.height - height) / 2
                width: root.emptyBelow ? Math.min(440, cards.width - 8)
                                       : Math.min(440, Math.max(200, cards.width - root.cardWidth - 16))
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
            previewTitle: root.editor.chain === "track" ? root.trackName : root.editor.chain
            previewIcon: Icons.tuning

            Instantiator {
                model: root.editor.kinds

                delegate: AppMenuItem {
                    required property var modelData

                    text: modelData.name
                    previewTitle: modelData.name
                    previewDetail: addMenu.previewTitle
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
            previewTitle: root.editor.currentName
            previewDetail: qsTr("Position %1 of %2").arg(at + 1).arg(root.editor.count)
            previewIcon: Icons.tuning

            AppMenuItem {
                command: "effects.bypass"
                text: cardMenu.off ? qsTr("Turn on") : qsTr("Turn off")
                previewTitle: root.editor.currentName
                previewDetail: cardMenu.off ? qsTr("On") : qsTr("Bypassed")
                onTriggered: root.editor.setBypassed(cardMenu.at, !cardMenu.off)
            }
            AppMenuItem {
                command: "effects.moveEarlier"
                text: qsTr("Move earlier")
                previewTitle: root.editor.currentName
                previewDetail: qsTr("Position %1 of %2").arg(cardMenu.at).arg(root.editor.count)
                enabled: cardMenu.at > 0
                onTriggered: root.editor.move(cardMenu.at, cardMenu.at - 1)
            }
            AppMenuItem {
                command: "effects.moveLater"
                text: qsTr("Move later")
                previewTitle: root.editor.currentName
                previewDetail: qsTr("Position %1 of %2").arg(cardMenu.at + 2).arg(root.editor.count)
                enabled: cardMenu.at >= 0 && cardMenu.at < root.editor.count - 1
                onTriggered: root.editor.move(cardMenu.at, cardMenu.at + 1)
            }
            AppMenuSeparator {}
            AppMenuItem {
                command: "effects.remove"
                text: qsTr("Remove")
                previewTitle: root.editor.currentName
                previewDetail: text
                previewIcon: Icons.trash
                onTriggered: root.editor.remove(cardMenu.at)
            }
        }
    }
}
