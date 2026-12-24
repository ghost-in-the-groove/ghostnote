// SPDX-License-Identifier: AGPL-3.0-or-later
// A group of the side panel: its heading, which stays at the top while its
// symbols pass under it, and its symbols in cards or rows. Made when it first
// comes near what is in sight.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property SymbolPanel panel
    /// The key of a symbol in a form and an amount, "" for none.
    required property var keyOf
    required property var group
    /// Its heading, which stays over the top of the list.
    required property real headingHeight
    /// How far the list is scrolled, and how tall what is in sight is.
    required property real scrolled
    required property real sight
    property bool rows: false
    property bool narrow: false
    /// The symbol whose forms are shown, "" for none.
    property string unfolded

    readonly property var members: group.symbols.filter(symbol => symbol.id !== "dynamic")
    readonly property PanelSymbolState dynamics: group.symbols.find(symbol => symbol.id === "dynamic") ?? null
    readonly property int lineCount: Math.ceil(members.length / columns)
    readonly property real gap: 4
    readonly property int columns: columnsIn(laidWidth)
    readonly property real cardWidth: cardIn(laidWidth)
    // What it takes before it is made: the same as after, but for its forms.
    readonly property real guessed: (dynamics ? Theme.scaled(narrow ? 76 : 38) + Theme.scaled(16) + 5 : 0)
                                    + lineCount * ((rows ? Theme.scaled(44)
                                                         : Math.max(Theme.scaled(88),
                                                                    Math.round((cardWidth - 8) * 6.4 / 11)
                                                                    + Theme.scaled(31) + 8)) + gap) - gap
    readonly property bool near: y < scrolled + 2 * sight && y + height > scrolled - sight
    property bool made: false
    /// The width its symbols are laid out for: its own while it is in sight.
    /// What does not follow the panel's edge as it is dragged, the groups out
    /// of sight and the pictures, is waiting() to settle().
    readonly property bool inSight: y < scrolled + sight && y + height > scrolled
    property real laidWidth
    /// The width its pictures are painted for.
    property real drawnFor

    signal waiting
    signal chosen(PanelSymbolState symbol, string form, int amount)
    signal unfold(PanelSymbolState symbol, Item over)
    signal menuRequested(PanelSymbolState symbol, Item over)
    /// The forms of one opened, in `box`, or grew there.
    signal formsShown(Item box)
    signal formsGrown(Item box)
    signal rested(Item over, PanelSymbolState symbol, string form, int amount)
    signal passed(Item over)

    /// The card of `symbol`, once made.
    function cardOf(id: string): Item {
        return body.item ? body.item.cardOf(id) : null;
    }

    function columnsIn(room: real): int {
        return rows ? (room + 20 >= Theme.scaled(440) ? 2 : 1)
                    : Math.max(2, Math.min(5, Math.floor((room - 7) / Theme.scaled(97))));
    }
    function cardIn(room: real): real {
        const across = columnsIn(room);
        return (room - (across - 1) * gap) / across;
    }
    // Not a property: onWidthChanged can run before a binding on the width does.
    function stale(): bool {
        return laidWidth !== width || drawnFor !== width;
    }
    /// Lays it out and paints it for its width; whether it was not already.
    function settle(): bool {
        if (!stale())
            return false;
        laidWidth = width;
        drawnFor = width;
        return true;
    }
    function follow() {
        if (!made) {
            settle();
        } else if (stale()) {
            if (inSight)
                laidWidth = width;
            waiting();
        }
    }

    onWidthChanged: follow()
    // Not at once: what it is in sight or near by takes its height, which
    // making it can change.
    onInSightChanged: seen.restart()
    onNearChanged: seen.restart()
    Timer {
        id: seen

        interval: 0
        onTriggered: {
            root.follow();
            root.made = root.made || root.near;
        }
    }
    Component.onCompleted: {
        settle();
        made = made || near;
    }

    height: heading.height + (body.item ? body.item.height : guessed)

    Rectangle {
        id: heading

        z: 1
        y: Math.max(0, Math.min(root.scrolled - root.y, root.height - height))
        width: parent.width
        height: root.headingHeight
        color: Theme.bar

        PlainLabel {
            x: 2
            y: 10
            width: parent.width - 4
            height: Theme.scaled(20)
            text: root.group.name
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            color: Theme.ink
            Accessible.role: Accessible.Heading
            Accessible.name: text
        }
    }

    Loader {
        id: body

        y: heading.height
        width: root.laidWidth
        active: root.made

        sourceComponent: Column {
            function cardOf(id: string): Item {
                for (let i = 0; i < lines.count; ++i) {
                    const card = lines.itemAt(i)?.cardOf(id);
                    if (card)
                        return card;
                }
                return null;
            }

            spacing: root.gap

            Loader {
                width: parent.width
                active: root.dynamics !== null
                visible: active
                sourceComponent: PaletteDynamics {
                    symbol: root.dynamics
                    narrow: root.narrow
                    onChosen: form => root.chosen(root.dynamics, form, 0)
                    onRested: (over, form) => root.rested(over, root.dynamics, form, 0)
                    onPassed: over => root.passed(over)
                }
            }

            Repeater {
                id: lines

                model: root.lineCount

                Column {
                    id: line

                    required property int index
                    readonly property var held: root.members.slice(index * root.columns,
                                                                   (index + 1) * root.columns)
                    readonly property PanelSymbolState open: held.find(symbol => symbol.id === root.unfolded)
                                                             ?? null

                    function cardOf(id: string): Item {
                        const at = held.findIndex(symbol => symbol.id === id);
                        return at < 0 ? null : cards.itemAt(at);
                    }

                    width: root.laidWidth
                    spacing: root.gap

                    Row {
                        spacing: root.gap

                        Repeater {
                            id: cards

                            model: line.held

                            PaletteCard {
                                id: card

                                required property PanelSymbolState modelData

                                symbol: modelData
                                key: root.keyOf(symbol, symbol.usualForm, 0)
                                row: root.rows
                                unfolded: root.unfolded === symbol.id
                                width: root.cardWidth
                                drawnWidth: root.cardIn(root.drawnFor)
                                onChosen: root.chosen(symbol, symbol.shown, 0)
                                onUnfold: root.unfold(symbol, card)
                                onMenuRequested: {
                                    if (hasForms)
                                        root.menuRequested(symbol, card);
                                }
                                onRested: over => root.rested(over, symbol, symbol.shown, 0)
                                onPassed: over => root.passed(over)
                            }
                        }
                    }
                    Loader {
                        width: parent.width
                        active: line.open !== null
                        visible: active
                        onLoaded: root.formsShown(item)
                        sourceComponent: Rectangle {
                            id: box

                            implicitHeight: forms.height + 14
                            onImplicitHeightChanged: root.formsGrown(box)
                            radius: 8
                            color: Theme.surface
                            border.width: 1
                            border.color: Theme.faint

                            PaletteForms {
                                id: forms

                                x: 7
                                y: 7
                                width: parent.width - 14
                                panel: root.panel
                                symbol: line.open
                                narrow: root.narrow
                                onChosen: (symbol, form, amount) => root.chosen(symbol, form, amount)
                                onRested: (over, symbol, form, amount) => root.rested(over, symbol, form, amount)
                                onPassed: over => root.passed(over)
                            }
                        }
                    }
                }
            }
        }
    }
}
