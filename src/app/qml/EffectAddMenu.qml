// SPDX-License-Identifier: AGPL-3.0-or-later
// The effects there are to add (ADR-0484): found by their name or by what they
// do, in groups, each with a line that says what it does.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root

    required property var desk
    readonly property EffectChainEditor editor: desk.editor
    /// The place of the chain it goes to, -1 for its end.
    property int slot: -1
    readonly property int columns: width >= Theme.scaled(440) ? 2 : 1
    /// The effects found, in groups. Each effect there is has a row, made once:
    /// what is typed shows and hides them.
    readonly property var groups: grouped(plain(search.text.trim()))
    readonly property var kinds: editor.kinds.map(kind => Object.assign({
            folded: plain([kind.name, kind.about, kind.group, kind.words].join(" "))
        }, kind))
    readonly property var every: grouped("")
    readonly property var kindsFound: [].concat(...groups.map(group => group.kinds.map(kind => kind.kind)))

    function grouped(term: string): var {
        const found = [];
        for (const kind of kinds) {
            if (!kind.folded.includes(term))
                continue;
            const last = found[found.length - 1];
            if (last?.name === kind.group)
                last.kinds.push(kind);
            else
                found.push({name: kind.group, kinds: [kind]});
        }
        return found;
    }

    /// Without capitals nor accents, so that either is found with or without.
    function plain(text: string): string {
        return text.toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g, "");
    }
    function openFor(from: Item, at: int) {
        slot = at;
        search.clear();
        parent = from;
        const window = from.Window;
        const over = from.mapToItem(null, 0, 0);
        x = Math.round((from.width - width) / 2);
        // Over what opened it when the room is there: the panel is at the foot.
        y = over.y > (window.height || 600) - over.y - from.height ? -height - 6 : from.height + 6;
        open();
    }
    function choose(kind: string) {
        const at = slot;
        close();
        if (editor.add(kind, at))
            desk.showAdded(editor.current);
    }
    function step(from: Item, by: int) {
        const all = [];
        for (let i = 0; i < sections.count; ++i) {
            const rows = sections.itemAt(i).rows;
            for (let j = 0; j < rows.count; ++j) {
                if (kindsFound.includes(rows.itemAt(j).modelData.kind))
                    all.push(rows.itemAt(j));
            }
        }
        const next = all[all.indexOf(from) + by];
        if (next)
            next.forceActiveFocus(Qt.TabFocusReason);
        else if (by < 0)
            search.forceActiveFocus(Qt.TabFocusReason);
    }

    objectName: "effectAddMenu"
    width: Math.min(Theme.scaled(520), (desk.Window.width || 520) - 16)
    height: Math.min(implicitHeight, Theme.scaled(560), (desk.Window.height || 600) - 16)
    margins: 8
    padding: 10
    focus: true
    onOpened: search.forceActiveFocus()
    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line
        Elevation { radius: parent.radius }
    }
    contentItem: Item {
        implicitHeight: search.height + 8 + list.contentHeight
        Field {
            id: search
            objectName: "effectAddSearch"
            width: parent.width - (paste.visible ? paste.width + 6 : 0)
            placeholderText: qsTr("Search by name or by what it does")
            Accessible.name: placeholderText
            onAccepted: {
                const first = root.groups[0]?.kinds[0];
                if (first)
                    root.choose(first.kind);
            }
            Keys.onDownPressed: root.step(null, 1)
        }
        ConsoleButton {
            id: paste
            visible: root.desk.backend.canPaste
            anchors.right: parent.right
            height: search.height
            text: qsTr("Paste effect")
            enabled: !root.editor.full
            onClicked: {
                root.close();
                if (root.desk.backend.pasteEffect(root.desk.channel))
                    root.desk.showAdded(root.editor.count - 1);
            }
        }
        Flickable {
            id: list
            y: search.height + 8
            width: parent.width
            height: parent.height - y
            contentHeight: Math.max(columnsRow.height, none.visible ? none.height : 0)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}
            PlainLabel {
                id: none
                visible: root.groups.length === 0
                height: Theme.scaled(44)
                verticalAlignment: Text.AlignVCenter
                text: qsTr("No effect is called that or does that")
                color: Theme.inkSoft
            }
            Flow {
                id: columnsRow
                width: parent.width
                height: {
                    // The groups go down one column and on in the next.
                    let whole = 0;
                    let tallest = 0;
                    for (const group of root.groups) {
                        const tall = Theme.scaled(24) + group.kinds.length * Theme.scaled(42) + 6;
                        whole += tall;
                        tallest = Math.max(tallest, tall);
                    }
                    return root.columns === 1 ? whole : Math.max(tallest, Math.ceil(whole / 2) + Theme.scaled(42));
                }
                flow: Flow.TopToBottom
                Repeater {
                    id: sections
                    model: root.every
                    Column {
                        id: section
                        required property var modelData
                        readonly property alias rows: kinds
                        visible: root.groups.some(group => group.name === modelData.name)
                        width: Math.floor((list.width - 8) / root.columns)
                        bottomPadding: 6
                        PlainLabel {
                            height: Theme.scaled(24)
                            padding: 0
                            leftPadding: 8
                            verticalAlignment: Text.AlignVCenter
                            text: section.modelData.name
                            font.pixelSize: Theme.fontSmall
                            font.weight: Font.DemiBold
                            color: Theme.inkSoft
                        }
                        Repeater {
                            id: kinds
                            model: section.modelData.kinds
                            AbstractButton {
                                id: one
                                required property var modelData
                                objectName: "effectAdd_" + modelData.kind
                                visible: root.kindsFound.includes(modelData.kind)
                                width: section.width
                                height: Theme.scaled(42)
                                hoverEnabled: true
                                enabled: !root.editor.full
                                focusPolicy: Qt.StrongFocus
                                Accessible.name: modelData.name
                                Accessible.description: modelData.about
                                onClicked: root.choose(modelData.kind)
                                Keys.onUpPressed: root.step(one, -1)
                                Keys.onDownPressed: root.step(one, 1)
                                Keys.onReturnPressed: click()
                                Keys.onEnterPressed: click()
                                HoverHandler { cursorShape: Qt.PointingHandCursor }
                                background: Rectangle {
                                    radius: Theme.radiusSmall
                                    color: one.down ? Theme.pressed : one.hovered || one.activeFocus ? Theme.hover : "transparent"
                                    border.width: one.visualFocus ? 2 : 0
                                    border.color: Theme.accentInk
                                }
                                contentItem: Item {
                                    Icon {
                                        x: 8
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 20
                                        height: 20
                                        path: Icons.effect(one.modelData.kind)
                                        color: Theme.inkSoft
                                    }
                                    Column {
                                        x: 38
                                        width: parent.width - x - 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        PlainLabel {
                                            width: parent.width
                                            padding: 0
                                            text: one.modelData.name
                                            elide: Text.ElideRight
                                            font.pixelSize: Theme.fontBody
                                            color: Theme.ink
                                        }
                                        PlainLabel {
                                            width: parent.width
                                            padding: 0
                                            text: one.modelData.about
                                            elide: Text.ElideRight
                                            font.pixelSize: Theme.fontCaption
                                            color: Theme.inkSoft
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
