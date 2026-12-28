// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App
import "SearchText.js" as SearchText

ColumnLayout {
    id: root

    required property PercussionEditor editor
    required property bool playing
    signal strike(int code)
    readonly property var families: [qsTr("All groups"), ...editor.families]
    spacing: 5

    Flow {
        Layout.fillWidth: true
        Layout.preferredHeight: childrenRect.height
        spacing: 5
        Field {
            id: search
            width: Math.min(196, root.width)
            height: Theme.toolSmall
            placeholderText: qsTr("Stroke or number")
            Accessible.name: placeholderText
            onAccepted: {
                if (/^\d{1,3}$/.test(text) && Number(text) < 128) {
                    root.strike(Number(text));
                    clear();
                }
            }
        }
        PopupComboBox {
            id: filter
            height: Theme.toolSmall
            popupWidthLimit: root.width
            model: [qsTr("All sounds"), qsTr("In use"), qsTr("Source kit"), qsTr("General MIDI")]
            Accessible.name: qsTr("Filter percussion")
        }
        PopupComboBox {
            id: family
            visible: root.families.length > 2
            model: root.families
            keepsChoice: false
            popupWidthLimit: root.width
            height: Theme.toolSmall
            Accessible.name: qsTr("All groups")
        }
        Chip {
            visible: root.editor.sources.length > 0
            enabled: !root.playing
            text: qsTr("Assign source…")
            onClicked: assignment.open()
        }
        PlainLabel {
            height: Theme.toolSmall
            verticalAlignment: Text.AlignVCenter
            text: qsTr("Stroke → playback key")
            color: Theme.inkSoft
            font.pixelSize: Theme.fontCaption
        }
    }

    AppDialog {
        id: assignment
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(Theme.scaled(352), parent ? parent.width - 24 : 352)
        title: qsTr("Assign source…")
        standardButtons: Dialog.Ok | Dialog.Cancel
        readonly property var targets: root.editor.strokes.filter(row => row.code > 0)
        function selectTarget() {
            const row = root.editor.sources[slot.currentIndex];
            if (row)
                destination.currentIndex = targets.findIndex(item => item.code === row.code);
        }
        onOpened: selectTarget()
        onAccepted: {
            if (destination.currentIndex >= 0)
                root.editor.assignSource(slot.currentIndex + 1, targets[destination.currentIndex].code);
        }
        Connections {
            target: root.editor
            function onKitChanged() { assignment.close(); }
        }
        contentItem: ColumnLayout {
            spacing: 8
            PreviewCard {
                readonly property var target: assignment.targets[destination.currentIndex]
                readonly property var source: root.editor.sources[slot.currentIndex]

                Layout.fillWidth: true
                icon: Icons.sound
                title: target ? target.name : qsTr("Stroke or number")
                detail: source && target ? qsTr("%1 → %2 · MIDI %3").arg(source.code).arg(target.code)
                                                                       .arg(target.midi) : ""
            }
            PlainLabel {
                text: qsTr("Source kit")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }
            PopupComboBox {
                id: slot
                popupWidthLimit: assignment.availableWidth
                model: root.editor.sources
                textRole: "title"
                Accessible.name: qsTr("Source kit")
                onActivated: assignment.selectTarget()
            }
            PlainLabel {
                text: qsTr("Stroke or number")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }
            PopupComboBox {
                id: destination
                popupWidthLimit: assignment.availableWidth
                model: assignment.targets.map(row => row.code + " · " + row.name)
                Accessible.name: qsTr("Stroke or number")
            }
            PlainLabel {
                Layout.fillWidth: true
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
                text: qsTr("Applies to this source throughout the track. The original MIDI number is kept.")
                wrapMode: Text.WordWrap
            }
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
        ScrollBar.vertical: Scroll {}
        model: FoundRows {
            key: "code"
            rows: {
                const query = SearchText.plain(search.text);
                return root.editor.strokes.filter(row => {
                    if (family.visible && family.currentIndex > 0 && row.family !== family.currentText)
                        return false;
                    if (filter.currentIndex === 1 && !row.used)
                        return false;
                    if (filter.currentIndex === 2 && !row.source)
                        return false;
                    if (filter.currentIndex === 3 && (row.code < 35 || row.code > 81))
                        return false;
                    return SearchText.plain(row.code + " " + row.name + " " + row.family + " " + row.source).includes(query);
                });
            }
            onPlacesChanged: list.positionViewAtBeginning()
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
