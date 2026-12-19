// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property PercussionEditor editor
    signal strike(int code)
    spacing: 5

    Flow {
        Layout.fillWidth: true
        Layout.preferredHeight: childrenRect.height
        spacing: 5
        TextField {
            id: search
            width: Math.min(196, root.width)
            height: Theme.toolSmall
            placeholderText: qsTr("Stroke or number")
            Accessible.name: placeholderText
            selectByMouse: true
            onAccepted: {
                if (/^\d{1,3}$/.test(text) && Number(text) < 128) {
                    root.strike(Number(text));
                    clear();
                }
            }
        }
        ComboBox {
            id: filter
            height: Theme.toolSmall
            width: Math.min(root.width, 152)
            model: [qsTr("All sounds"), qsTr("In use"), qsTr("Source kit"), qsTr("General MIDI")]
            Accessible.name: qsTr("Filter percussion")
        }
        PlainLabel {
            height: Theme.toolSmall
            verticalAlignment: Text.AlignVCenter
            text: qsTr("Stroke → playback key")
            color: Theme.inkSoft
            font.pixelSize: Theme.fontCaption
        }
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0
        clip: true
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        model: {
            const query = search.text.trim().toLowerCase();
            return root.editor.strokes.filter(row => {
                if (filter.currentIndex === 1 && !row.used)
                    return false;
                if (filter.currentIndex === 2 && !row.source)
                    return false;
                if (filter.currentIndex === 3 && (row.code < 35 || row.code > 81))
                    return false;
                return (row.code + " " + row.name + " " + row.family + " " + row.source).toLowerCase().includes(query);
            });
        }
        PlainLabel {
            anchors.centerIn: parent
            visible: list.count === 0
            text: qsTr("No matching strokes")
            color: Theme.inkSoft
        }
        delegate: AbstractButton {
            id: entry
            required property var modelData
            width: list.width - 10
            height: Theme.toolSmall + 4
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            text: modelData.name
            Accessible.name: modelData.code + " " + text
            onClicked: root.strike(modelData.code)
            background: Rectangle {
                color: root.editor.active.includes(entry.modelData.code) ? Theme.accentWash
                     : entry.hovered ? Theme.hover : "transparent"
                border.color: entry.visualFocus ? Theme.accentInk : "transparent"
                radius: Theme.radiusSmall
            }
            contentItem: RowLayout {
                spacing: 8
                PlainLabel {
                    Layout.preferredWidth: 76
                    text: entry.modelData.code + " → " + entry.modelData.midi
                    color: entry.modelData.used ? Theme.accentInk : Theme.inkSoft
                    font: Theme.figuresCaption
                    horizontalAlignment: Text.AlignHCenter
                }
                PlainLabel {
                    Layout.fillWidth: true
                    color: Theme.ink
                    text: entry.modelData.name
                    font.pixelSize: Theme.fontBody
                    elide: Text.ElideRight
                }
                PlainLabel {
                    visible: list.width > 540
                    Layout.preferredWidth: list.width * 0.35
                    text: entry.modelData.source
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                }
                PlainLabel {
                    visible: list.width > 320
                    Layout.preferredWidth: 112
                    color: Theme.inkSoft
                    text: entry.modelData.family
                    font.pixelSize: Theme.fontCaption
                }
            }
        }
    }
}
