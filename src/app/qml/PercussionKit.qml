// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Flickable {
    id: root

    required property PercussionEditor editor
    signal strike(int code, int piece)
    readonly property var layout: [
        [49, 80, 52, 94, true], [50, 210, 54, 86, false],
        [47, 326, 52, 92, false], [57, 451, 48, 86, true],
        [51, 582, 67, 117, true], [42, 57, 157, 89, true],
        [38, 177, 160, 105, false], [36, 308, 168, 126, false],
        [43, 451, 169, 114, false], [44, 582, 186, 83, false]
    ]
    readonly property var extra: editor.strokes.filter(stroke => stroke.used
        && !layout.some(item => item[0] === stroke.code))
    readonly property real scaleFactor: Math.max(0.65, Math.min(height / 240, width / 660, 1.65))
    contentWidth: Math.max(width, 660 * scaleFactor + (extra.length ? 172 : 0))
    contentHeight: Math.max(240 * scaleFactor, extras.height)
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    ScrollBar.horizontal: ScrollBar {}
    ScrollBar.vertical: ScrollBar {}

    Item {
        width: 660
        height: 240
        scale: root.scaleFactor
        transformOrigin: Item.TopLeft
        x: (root.contentWidth - (root.extra.length ? 172 : 0) - width * scale) / 2
        y: Math.max(0, (root.height - height * scale) / 2)
        Repeater {
            model: root.layout
            AbstractButton {
                id: piece
                required property var modelData
                readonly property int code: modelData[0]
                readonly property bool cymbal: modelData[4]
                readonly property bool lit: root.editor.strokes.some(row => row.piece === code
                                                    && root.editor.active.includes(row.code))
                width: modelData[3]
                height: width
                x: modelData[1] - width / 2
                y: modelData[2] - height / 2
                text: root.editor.label(code)
                focusPolicy: Qt.TabFocus
                hoverEnabled: true
                Accessible.name: text
                onClicked: root.strike(code, code)
                background: Rectangle {
                    radius: width / 2
                    color: piece.lit ? Theme.accent : piece.cymbal ? Qt.tint(Theme.surface, "#409F741D") : Theme.surface
                    border.width: piece.visualFocus || piece.lit || piece.hovered ? 4 : 2
                    border.color: piece.visualFocus || piece.hovered ? Theme.accentInk : piece.lit ? Theme.accent : Theme.gauge
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 7
                        radius: width / 2
                        color: piece.down ? Theme.pressed : "transparent"
                        border.color: Theme.gauge
                    }
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 13
                        visible: piece.cymbal
                        width: 11
                        height: width
                        radius: width / 2
                        color: Theme.gauge
                    }
                }
                contentItem: PlainLabel {
                    text: piece.text
                    color: piece.lit ? Theme.accentText : Theme.ink
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    leftPadding: 9
                    rightPadding: 9
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
    Column {
        id: extras
        x: root.contentWidth - 166
        spacing: 5
        Repeater {
            model: root.extra
            Chip {
                required property var modelData
                width: 156
                text: modelData.name
                tip: modelData.source
                on: root.editor.active.includes(modelData.code)
                onClicked: root.strike(modelData.code, modelData.piece)
            }
        }
    }
}
