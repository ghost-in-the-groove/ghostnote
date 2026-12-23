// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ListView {
    id: root

    required property PercussionEditor editor
    required property bool playing
    // By number, so that a level that changes keeps its row, and the keyboard
    // on the fader that changed it.
    model: editor.groups.length
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    PlainLabel {
        anchors.centerIn: parent
        visible: root.count === 0
        text: qsTr("Add hits to mix the kit.")
        color: Theme.inkSoft
    }

    delegate: Item {
        id: row
        required property int index
        readonly property var group: root.editor.groups[index] ?? {
            "group": -1, "name": "", "hits": 0, "voices": "", "measures": 0,
            "volume": 100, "pan": 0, "mute": false, "solo": false
        }
        width: root.width - 12
        height: controls.implicitHeight + 8
        enabled: !root.playing
        function apply(volume: int, pan: int, mute: bool, solo: bool) {
            root.editor.mix(group.group, volume, pan, mute, solo);
        }

        Flow {
            id: controls
            width: parent.width
            spacing: 5
            PlainLabel {
                height: Theme.toolSmall
                width: 110
                text: row.group.name
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }
            Chip {
                text: qsTr("M")
                tip: qsTr("Mute %1").arg(row.group.name)
                Accessible.name: tip
                on: row.group.mute
                onClicked: row.apply(row.group.volume, row.group.pan, !on, row.group.solo)
            }
            Chip {
                text: qsTr("S")
                tip: qsTr("Solo %1").arg(row.group.name)
                Accessible.name: tip
                on: row.group.solo
                onClicked: row.apply(row.group.volume, row.group.pan, row.group.mute, !on)
            }
            Row {
                height: Theme.toolSmall
                Fader {
                    id: gain
                    height: parent.height
                    width: Math.min(150, root.width * 0.22)
                    from: 0
                    to: 100
                    stepSize: 1
                    value: row.group.volume
                    tip: qsTr("Volume of %1").arg(row.group.name)
                    onReleased: {
                        if (value !== row.group.volume)
                            row.apply(value, row.group.pan, row.group.mute, row.group.solo);
                    }
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 44
                    color: Theme.inkSoft
                    font: Theme.figuresCaption
                    text: Math.round(gain.value) + "%"
                }
            }
            Row {
                height: Theme.toolSmall
                Fader {
                    id: pan
                    height: parent.height
                    width: Math.min(120, root.width * 0.21)
                    from: -100
                    to: 100
                    stepSize: 1
                    centred: true
                    value: row.group.pan
                    tip: qsTr("Pan of %1").arg(row.group.name)
                    onReleased: {
                        if (value !== row.group.pan)
                            row.apply(row.group.volume, value, row.group.mute, row.group.solo);
                    }
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 54
                    color: Theme.inkSoft
                    font: Theme.figuresCaption
                    text: Math.round(pan.value) === 0 ? qsTr("Center") : Math.round(pan.value)
                }
            }
            Chip {
                enabled: row.group.hits > 0
                text: qsTr("Extract…")
                tip: qsTr("Move this group to a separate track")
                onClicked: {
                    preview.group = row.group;
                    preview.open();
                }
            }
        }
    }

    AppDialog {
        id: preview
        property var group: null
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(Theme.scaled(370), parent ? parent.width - 24 : 370)
        title: qsTr("Extract percussion")
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: ColumnLayout {
            spacing: 10
            PreviewCard {
                Layout.fillWidth: true
                icon: Icons.trackList
                title: preview.group ? qsTr("New track · %1").arg(preview.group.name) : ""
                detail: preview.group ? [qsTr("%n hit(s)", "", preview.group.hits),
                                         qsTr("%n measure(s)", "", preview.group.measures),
                                         qsTr("Voices %1").arg(preview.group.voices)].join(" · ") : ""
            }
            PlainLabel {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Shared effects will run on each track separately.")
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
        }
        onOpened: standardButton(Dialog.Ok).text = qsTr("Extract")
        onAccepted: root.editor.extract(group.group)
        Connections {
            target: root.editor
            function onKitChanged() { preview.close(); }
        }
    }
}
