// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import Ghostnote.App

Popup {
    id: root
    required property RigEditor editor
    signal picked(string kind)
    readonly property var entries: {
        const query = search.text.trim().toLowerCase();
        const entries = [];
        for (const section of editor.blockCategories) {
            for (const effect of section.kinds) {
                const family = effect.kind === "amp" ? "Ghostnote Circuits" : effect.kind === "capture" ? "Ghostnote Captures" : section.title;
                const line = [effect.name, effect.kind, family].join(" ").toLowerCase();
                if (line.includes(query))
                    entries.push({
                        name: effect.name,
                        kind: effect.kind,
                        family: family
                    });
            }
        }
        return entries;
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
            model: root.entries
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            FocusFollower {
                view: list
            }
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
