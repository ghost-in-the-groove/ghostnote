// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import Ghostnote.App
import "SearchText.js" as SearchText

Popup {
    id: root
    objectName: "rigBlocks"
    required property RigEditor editor
    signal picked(string kind)
    /// Every block, apart from what is typed: reading the editor's list costs.
    readonly property var blocks: {
        const blocks = [];
        if (!visible)
            return blocks;
        for (const section of editor.blockCategories) {
            for (const effect of section.kinds) {
                const family = effect.kind === "amp" ? "Ghostnote Circuits" : effect.kind === "capture" ? "Ghostnote Captures" : section.title;
                blocks.push({
                    name: effect.name,
                    kind: effect.kind,
                    family: family
                });
            }
        }
        return blocks;
    }
    readonly property var entries: {
        const query = SearchText.plain(search.text);
        return blocks.filter(block => SearchText.plain([block.name, block.kind, block.family].join(" ")).includes(query));
    }
    function choose(index: int) {
        if (index >= 0 && index < entries.length && !editor.full) {
            const kind = entries[index].kind;
            close();
            picked(kind);
        }
    }
    width: Math.min(350, parent.width)
    height: Math.min(398, Math.max(175, parent.height))
    padding: 10
    focus: true
    onOpened: {
        search.clear();
        search.forceActiveFocus();
        list.currentIndex = 0;
    }
    background: Rectangle {
        color: RigIcons.panel
        radius: 9
        border.color: RigIcons.edge
    }
    contentItem: Column {
        spacing: 7
        Basic.TextField {
            id: search
            height: 34
            leftPadding: 12
            rightPadding: 12
            color: Theme.pearl
            placeholderTextColor: RigIcons.silver
            selectionColor: RigIcons.mint
            selectedTextColor: RigIcons.well
            background: Rectangle {
                color: RigIcons.well
                radius: 6
                border.color: search.activeFocus ? RigIcons.mint : RigIcons.edge
            }
            width: parent.width
            placeholderText: qsTr("Find a block")
            Accessible.name: placeholderText
            selectByMouse: true
            onTextChanged: list.currentIndex = 0
            Keys.onDownPressed: list.incrementCurrentIndex()
            Keys.onUpPressed: list.decrementCurrentIndex()
            onAccepted: root.choose(list.currentIndex)
        }
        ListView {
            id: list
            width: parent.width
            height: parent.height - search.height - 7
            clip: true
            model: FoundRows {
                rows: root.entries
                onRowsChanged: list.positionViewAtBeginning()
            }
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}
            delegate: AbstractButton {
                id: option
                required property int index
                required property var modelData
                width: list.width - 9
                height: 39
                hoverEnabled: true
                Accessible.name: modelData.name + " " + modelData.family
                onClicked: root.choose(index)
                background: Rectangle {
                    radius: 5
                    color: option.hovered ? Theme.nightHover : option.ListView.isCurrentItem ? "#243b36" : "transparent"
                }
                contentItem: Item {
                    PlainLabel {
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.right: group.left
                        anchors.verticalCenter: parent.verticalCenter
                        text: option.modelData.name
                        font.bold: true
                        color: Theme.pearl
                        elide: Text.ElideRight
                    }
                    PlainLabel {
                        id: group
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: option.modelData.family
                        font.pixelSize: Theme.fontCaption
                        color: RigIcons.mint
                    }
                }
            }
            PlainLabel {
                anchors.centerIn: parent
                visible: list.count === 0
                text: qsTr("No matching blocks")
                color: RigIcons.silver
            }
        }
    }
}
