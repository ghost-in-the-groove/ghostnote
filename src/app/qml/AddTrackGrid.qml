// SPDX-License-Identifier: AGPL-3.0-or-later
// The instruments of a family, or those found, in the Add track window
// (ADR-0485): a card each, in lines, under headings where they come in groups.
// The one chosen shows as the track will: in its colour and with its drawing.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    /// The entries (InstrumentChoices), and which of them is chosen.
    property var rows: []
    property int current: -1
    /// The track set up from the chosen one.
    required property TrackDraft draft
    property var favourites: []
    /// Whether the groups of the entries have headings.
    property bool headed: false
    /// Whether they are few enough for large cards.
    property bool large: false
    property int columns: 4
    property int cell: Theme.scaled(40)
    property int gap: Theme.scaled(6)
    property int tileSize: Theme.scaled(30)
    property int iconSize: Theme.scaled(20)

    /// One is pointed at or picked with the keyboard, is to be added at once, or
    /// is to be kept among the usual ones or not.
    signal chosen(int index)
    signal taken(int index)
    signal starred(string id)

    // The lines of the view: a heading, or how many cards from which one.
    readonly property var lines: {
        const made = [];
        let group = "";
        for (let i = 0; i < rows.length;) {
            if (headed && rows[i].group !== group) {
                group = rows[i].group;
                made.push({heading: group, from: -1, count: 0});
            }
            let count = 1;
            while (count < columns && i + count < rows.length
                   && (!headed || rows[i + count].group === group))
                ++count;
            made.push({heading: "", from: i, count: count});
            i += count;
        }
        return made;
    }

    function lineOf(index: int): int {
        return lines.findIndex(line => line.from >= 0 && index >= line.from
                                       && index < line.from + line.count);
    }

    /// The entry `across` cards and `down` lines away from the chosen one, or
    /// the nearest there is.
    function beside(across: int, down: int): int {
        if (rows.length === 0)
            return -1;
        if (down === 0)
            return Math.max(0, Math.min(rows.length - 1, current + across));
        const at = lineOf(current);
        if (at < 0)
            return 0;
        for (let next = at + down; next >= 0 && next < lines.length; next += down) {
            if (lines[next].from >= 0)
                return lines[next].from + Math.min(current - lines[at].from, lines[next].count - 1);
        }
        return current;
    }

    function show(index: int) {
        const line = lineOf(index);
        if (line < 0)
            return;
        // With the heading over it.
        if (line > 0 && lines[line - 1].from < 0)
            view.positionViewAtIndex(line - 1, ListView.Contain);
        view.positionViewAtIndex(line, ListView.Contain);
    }

    function showFirst() {
        view.positionViewAtBeginning();
    }

    // Picks the one beside with the keyboard, which goes with it.
    function goBeside(across: int, down: int) {
        const to = beside(across, down);
        if (to < 0)
            return;
        chosen(to);
        show(to);
        const line = lineOf(to);
        view.itemAtIndex(line)?.card(to - lines[line].from)?.forceActiveFocus(Qt.TabFocusReason);
    }

    ListView {
        id: view

        readonly property bool scrolls: contentHeight > height

        objectName: "addTrackResultList"
        anchors.fill: parent
        clip: true
        spacing: root.gap
        model: root.lines
        // A line or two past the view, for Tab to go on to.
        cacheBuffer: Theme.scaled(100)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}

        delegate: Item {
            id: line

            required property var modelData
            readonly property bool isHeading: modelData.from < 0

            function card(at: int): Item {
                return cards.itemAt(at);
            }

            width: view.width - (view.scrolls ? 12 : 0)
            height: isHeading ? heading.implicitHeight + Theme.scaled(4)
                              : root.large ? Math.round(root.cell * 2.17) : root.cell

            PlainLabel {
                id: heading

                visible: line.isHeading
                anchors.bottom: parent.bottom
                text: line.modelData.heading
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.inkSoft
            }

            Row {
                spacing: root.gap

                Repeater {
                    id: cards

                    model: line.modelData.count

                    delegate: Item {
                        id: card

                        required property int modelData
                        readonly property int at: line.modelData.from + modelData
                        readonly property var entry: root.rows[at] ?? ({id: "", name: "", icon: "", detail: "", family: ""})
                        readonly property bool selected: at === root.current
                        readonly property bool favourite: root.favourites.includes(entry.id)
                        readonly property color hue: Themes.shownTrackColour(root.draft.colour)

                        objectName: "addTrackCard-" + entry.id
                        width: (line.width - (root.columns - 1) * root.gap) / root.columns
                        height: line.height
                        activeFocusOnTab: true
                        Accessible.role: Accessible.ListItem
                        Accessible.name: entry.detail.length > 0 ? entry.name + ", " + entry.detail : entry.name
                        Accessible.selected: selected
                        Accessible.focusable: true
                        Accessible.onPressAction: root.chosen(at)

                        Keys.onUpPressed: root.goBeside(0, -1)
                        Keys.onDownPressed: root.goBeside(0, 1)
                        Keys.onLeftPressed: root.goBeside(-1, 0)
                        Keys.onRightPressed: root.goBeside(1, 0)
                        Keys.onSpacePressed: root.chosen(at)
                        Keys.onReturnPressed: root.taken(at)
                        Keys.onEnterPressed: root.taken(at)

                        HoverHandler {
                            id: pointer
                            cursorShape: Qt.PointingHandCursor
                        }
                        TapHandler {
                            onTapped: root.chosen(card.at)
                            onDoubleTapped: root.taken(card.at)
                        }

                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radiusCard
                            color: card.selected ? Theme.accentWash : pointer.hovered ? Theme.hover : "transparent"
                            border.width: card.activeFocus ? 2 : card.selected ? 1 : 0
                            border.color: card.activeFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.4)
                        }

                        Rectangle {
                            id: tile

                            x: root.large ? (card.width - width) / 2 : Theme.scaled(6)
                            y: root.large ? (card.height - height - name.height - Theme.scaled(7)) / 2
                                          : (card.height - height) / 2
                            width: root.large ? Math.round(root.tileSize * 1.45) : root.tileSize
                            height: width
                            radius: root.large ? Theme.radiusCard : Theme.radiusSmall
                            color: Qt.alpha(card.selected ? card.hue : Theme.ink, Theme.dark ? 0.22 : 0.14)

                            Icon {
                                anchors.centerIn: parent
                                width: root.large ? Math.round(root.iconSize * 1.6) : root.iconSize
                                height: width
                                solid: true
                                path: Icons.instrument(card.selected ? root.draft.icon : card.entry.icon)
                                color: card.selected ? card.hue : Theme.ink
                            }
                        }
                        Column {
                            id: name

                            x: root.large ? Theme.scaled(8) : tile.width + Theme.scaled(14)
                            y: root.large ? tile.y + tile.height + Theme.scaled(7) : (card.height - height) / 2
                            width: root.large ? card.width - Theme.scaled(16)
                                              : card.width - tile.width - Theme.scaled(star.visible ? 40 : 20)

                            PlainLabel {
                                id: title

                                width: parent.width
                                horizontalAlignment: root.large ? Text.AlignHCenter : Text.AlignLeft
                                text: card.entry.name
                                font.pixelSize: Theme.fontBody
                                font.weight: root.large && card.selected ? Font.DemiBold : Font.Normal
                                color: Theme.ink
                                elide: Text.ElideRight
                            }
                            PlainLabel {
                                visible: card.entry.detail.length > 0
                                width: parent.width
                                text: card.entry.detail
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                                elide: Text.ElideRight
                            }
                        }

                        AbstractButton {
                            id: star

                            objectName: "addTrackStar-" + card.entry.id
                            visible: card.entry.family !== "midi"
                                     && (card.favourite || card.selected || pointer.hovered || activeFocus)
                            x: card.width - width - Theme.scaled(root.large ? 5 : 3)
                            y: root.large ? Theme.scaled(5) : (card.height - height) / 2
                            width: Theme.scaled(22)
                            height: Theme.scaled(26)
                            hoverEnabled: true
                            focusPolicy: Qt.TabFocus
                            Accessible.name: card.favourite ? qsTr("Remove %1 from the usual ones").arg(card.entry.name)
                                                            : qsTr("Keep %1 among the usual ones").arg(card.entry.name)
                            Accessible.checked: card.favourite
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: card.favourite ? qsTr("Remove from the usual ones")
                                                         : qsTr("Keep among the usual ones")
                            onClicked: root.starred(card.entry.id)

                            HoverHandler {
                                cursorShape: Qt.PointingHandCursor
                            }
                            background: Rectangle {
                                radius: Theme.radiusSmall
                                color: star.down ? Theme.pressed : star.hovered ? Theme.hover : "transparent"
                                border.width: star.visualFocus ? 2 : 0
                                border.color: Theme.accentInk
                            }
                            contentItem: Item {
                                Icon {
                                    anchors.centerIn: parent
                                    width: Theme.scaled(16)
                                    height: width
                                    path: Icons.star
                                    filled: card.favourite
                                    color: card.favourite ? Theme.accentInk : Theme.inkSoft
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
