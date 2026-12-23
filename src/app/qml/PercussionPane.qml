// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property real position
    signal audition(int midi)
    property int chosen: -1
    property int selected: -1
    readonly property int page: chosen < 0 ? (kit.padsFirst ? 1 : 0) : chosen
    readonly property int track: document ? document.caretTrack : -1
    readonly property bool playing: position >= 0
    readonly property var options: selected < 0 ? kit.choices
        : kit.strokes.filter(row => row.piece === selected).map(row => row.code)

    onTrackChanged: {
        chosen = -1;
        selected = -1;
    }
    function play(code: int) {
        root.audition(code);
        if (!root.playing)
            kit.hit(code);
    }
    PercussionEditor {
        id: kit
        document: root.document
        position: root.position
        onLaneChanged: root.selected = -1
    }
    Connections {
        target: root.document
        function onPercussionRequested() {
            root.chosen = 2;
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 5

        Flickable {
            id: toolStrip

            Layout.fillWidth: true
            Layout.preferredHeight: Theme.toolSmall + (contentWidth > width ? 5 : 0) // its bar under the chips
            clip: true
            contentWidth: toolbar.width
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.horizontal: Scroll {
                implicitHeight: 3
                padding: 0
            }

            SidewaysWheel { view: toolStrip }

            Row {
                id: toolbar
                spacing: 4
                Repeater {
                    model: [qsTr("Kit"), qsTr("Pads"), qsTr("Map"), qsTr("Mix")]
                    Chip {
                        required property int index
                        required property string modelData
                        text: modelData
                        on: root.page === index
                        onClicked: root.chosen = index
                    }
                }
                Item { width: 7; height: 1 }
                Repeater {
                    model: root.page < 2 ? root.options : []
                    Chip {
                        required property int index
                        required property int modelData
                        text: (root.selected < 0 ? (index + 1) + "  " : "") + kit.label(modelData)
                        on: kit.active.includes(modelData)
                        fontSize: Theme.fontCaption
                        tip: qsTr("Stroke %1").arg(modelData)
                        onClicked: root.play(modelData)
                    }
                }
                Chip {
                    visible: root.selected >= 0 && root.page < 2
                    text: qsTr("Follow caret")
                    onClicked: root.selected = -1
                }
                Chip {
                    visible: root.page === 3
                    text: qsTr("Brushes")
                    tip: qsTr("Soften the snare on the built-in synthesizer")
                    on: kit.brushes
                    enabled: !root.playing
                    onClicked: kit.useBrushes(!kit.brushes)
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            clip: true
            sourceComponent: root.page === 0 ? graphic : root.page === 1 ? pads
                           : root.page === 2 ? map : mixer
        }
    }
    Component {
        id: graphic
        PercussionKit {
            editor: kit
            onStrike: (code, piece) => {
                root.selected = piece;
                root.play(code);
            }
        }
    }
    Component {
        id: pads
        PercussionPads {
            editor: kit
            onStrike: (code, piece) => {
                root.selected = piece;
                root.play(code);
            }
        }
    }
    Component {
        id: map
        PercussionMap {
            editor: kit
            playing: root.playing
            onStrike: code => root.play(code)
        }
    }
    Component {
        id: mixer
        PercussionMixer {
            editor: kit
            playing: root.playing
        }
    }
}
