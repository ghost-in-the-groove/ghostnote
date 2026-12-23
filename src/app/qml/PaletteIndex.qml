// SPDX-License-Identifier: AGPL-3.0-or-later
// The groups of the side panel by name, to jump to one: the one in sight is
// lit, those with something on the note have a dot.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    required property var groups
    /// The ids of the groups with a symbol of the note's.
    property var marked: []
    property int current: -1
    /// One line that scrolls instead of as many as they need.
    property bool narrow: false

    readonly property real side: 7
    readonly property real gap: 2

    signal jumped(int index)

    implicitHeight: narrow ? Theme.scaled(26) + 12 : rows.height + 12
    color: Theme.surface

    onCurrentChanged: bringInSight()

    function bringInSight() {
        const tab = tabs.itemAt(current);
        if (narrow && tab)
            strip.contentX = Math.max(0, Math.min(strip.contentWidth - strip.width,
                                                  tab.x + tab.width / 2 - strip.width / 2));
    }

    // The names, each with the width it takes, on lines no wider than `room`.
    function broken(all: var, room: real): var {
        const lines = [[]];
        let used = 0;
        for (const tab of all) {
            if (used > 0 && used + gap + tab.wide > room) {
                lines.push([]);
                used = 0;
            }
            lines[lines.length - 1].push(tab);
            used += (used > 0 ? gap : 0) + tab.wide;
        }
        return lines;
    }
    // On as few lines as they fit, each about as full, stretched to fill them.
    function arrange() {
        const room = root.width - 2 * side;
        const all = [];
        for (let i = 0; i < tabs.count; ++i) {
            const tab = tabs.itemAt(i);
            if (!tab)
                return;
            all.push({item: tab, wide: tab.implicitWidth});
        }
        let lines = narrow ? [all] : broken(all, room);
        for (let less = room - 8; lines.length > 1 && less > room / 2; less -= 8) {
            const evener = broken(all, less);
            if (evener.length > lines.length)
                break;
            lines = evener;
        }
        let y = 0;
        let right = 0;
        for (const line of lines) {
            const taken = line.reduce((sum, tab) => sum + tab.wide, gap * (line.length - 1));
            const spare = narrow ? 0 : Math.max(0, room - taken) / Math.max(1, line.length);
            let x = 0;
            for (const tab of line) {
                tab.item.x = x;
                tab.item.y = y;
                tab.item.width = tab.wide + spare;
                x += tab.wide + spare + gap;
            }
            right = Math.max(right, x);
            y += Theme.scaled(26) + gap;
        }
        rows.height = Math.max(0, y - gap);
        rows.width = narrow ? right : room;
    }

    onWidthChanged: Qt.callLater(arrange)
    onNarrowChanged: Qt.callLater(arrange)
    onGroupsChanged: Qt.callLater(arrange)
    Component.onCompleted: arrange()

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }
    Rectangle {
        y: parent.height - 1
        width: parent.width
        height: 1
        color: Theme.line
    }

    Flickable {
        id: strip

        x: root.side
        y: 6
        width: parent.width - 2 * root.side
        height: parent.height - 12
        contentWidth: rows.width
        interactive: root.narrow
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: Scroll {
            policy: ScrollBar.AlwaysOff
        }
        SidewaysWheel {
            view: strip
            enabled: strip.interactive
        }
        Accessible.role: Accessible.PageTabList
        Accessible.name: qsTranslate("EffectsPalette", "Groups of symbols")

        Item {
            id: rows

            Repeater {
                id: tabs

                model: root.groups

                AbstractButton {
                    id: tab

                    required property var modelData
                    required property int index
                    readonly property bool lit: index === root.current
                    readonly property bool dotted: root.marked.indexOf(modelData.id) >= 0

                    objectName: "group-" + modelData.id
                    implicitWidth: Math.ceil(word.implicitWidth) + 12
                    width: implicitWidth
                    height: Theme.scaled(26)
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.name
                    Accessible.selected: lit
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onImplicitWidthChanged: Qt.callLater(root.arrange)
                    onClicked: root.jumped(index)

                    HoverHandler { cursorShape: Qt.PointingHandCursor }

                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: tab.lit ? Qt.alpha(Theme.accentInk, 0.15)
                                       : tab.hovered ? Theme.hover : "transparent"
                        border.width: tab.visualFocus ? 2 : 0
                        border.color: Theme.accentInk

                        Rectangle {
                            anchors.right: parent.right
                            anchors.rightMargin: 3
                            y: 4
                            width: 5
                            height: 5
                            radius: 2.5
                            visible: tab.dotted
                            color: Theme.accent
                        }
                    }
                    contentItem: PlainLabel {
                        id: word

                        text: tab.modelData.shortName
                        font.pixelSize: Theme.fontBody
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: tab.lit ? Theme.accentInk : tab.hovered ? Theme.ink : Theme.inkSoft
                    }
                }
            }
        }
    }

    // There is more to the right.
    Rectangle {
        x: strip.x + strip.width - width
        y: strip.y
        width: Theme.scaled(32)
        height: strip.height
        visible: root.narrow && !strip.atXEnd
        gradient: Gradient {
            orientation: Gradient.Horizontal

            GradientStop { position: 0; color: Qt.alpha(root.color, 0) }
            GradientStop { position: 1; color: root.color }
        }
    }
}
