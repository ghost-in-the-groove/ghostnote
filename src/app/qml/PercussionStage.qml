// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

Item {
    id: stage

    required property PercussionPane pane
    readonly property bool strip: pane.design === 2 || width < Theme.scaled(680) || height < Theme.scaled(165)
    readonly property bool footer: height >= Theme.scaled(strip ? 274 : 228)
    readonly property real sideWidth: Math.min(width * 0.37, Theme.scaled(pane.design === 1 ? 314 : 346))

    Loader {
        id: instrument
        width: stage.strip ? stage.width : stage.width - inspector.width
        height: Math.max(0, stage.height - info.height - (stage.strip ? inspector.height : 0))
        sourceComponent: stage.pane.page === 0 ? kit : pads
    }
    Component {
        id: kit
        PercussionKit { pane: stage.pane }
    }
    Component {
        id: pads
        PercussionPads {
            editor: stage.pane.editor
            flashed: stage.pane.flashed
            onStrike: (code, piece) => stage.pane.play(code)
        }
    }

    Rectangle {
        id: info
        y: instrument.height
        width: instrument.width
        height: stage.footer ? Theme.scaled(33) : 0
        visible: stage.footer
        color: Theme.bar
        Rectangle { width: parent.width; height: 1; color: Theme.line }
        PlainLabel {
            id: status
            anchors.left: parent.left
            anchors.leftMargin: Theme.scaled(18)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, legend.x - x - 10)
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            text: {
                const pane = stage.pane;
                const hits = pane.flashed >= 0 ? [pane.flashed] : pane.editor.active;
                const names = hits.map(code => pane.editor.label(code)).join(" · ");
                const count = pane.page === 0 ? instrument.item?.pieceCount ?? 0 : 0;
                const title = names || pane.editor.label(pane.variation);
                return count ? title + "    |    " + qsTr("%n pieces", "", count) : title;
            }
        }
        Row {
            id: legend
            anchors.right: parent.right
            anchors.rightMargin: Theme.scaled(18)
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 9
                height: 9
                radius: 5
                color: Theme.accent
            }
            PlainLabel {
                text: qsTr("Current")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
            }
            Item { width: 5; height: 1 }
            Rectangle {
                visible: stage.pane.showNext
                anchors.verticalCenter: parent.verticalCenter
                width: 9
                height: 9
                radius: 5
                color: "transparent"
                border.color: Theme.beatInk
            }
            PlainLabel {
                visible: stage.pane.showNext
                text: qsTr("Next")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
            }
        }
    }
    PercussionInspector {
        id: inspector
        pane: stage.pane
        strip: stage.strip
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        width: strip ? stage.width : stage.sideWidth
        height: strip ? Math.min(stage.height, Theme.scaled(stage.height < 210 ? 46 : 62)) : stage.height
    }
}
