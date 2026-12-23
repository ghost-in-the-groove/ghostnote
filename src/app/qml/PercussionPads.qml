// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

GridView {
    id: pads

    objectName: "percussionPads"
    required property PercussionEditor editor
    property int flashed: -1
    signal strike(int code, int piece)
    readonly property var defaults: [36, 38, 42, 46, 44, 49, 51, 53, 50, 47, 43, 57, 63, 64, 60, 61]
    cellWidth: width / Math.max(1, Math.min(8, Math.floor(width / 116)))
    cellHeight: Math.max(58, Math.min(96, height / 2))
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    /// The usual pieces, and the others the track has.
    readonly property var shown: editor.strokes.filter(row => row.used || defaults.includes(row.code))
    // By their number: a stroke written leaves each pad in its place, with the
    // keyboard.
    model: shown.length
    ScrollBar.vertical: Scroll {}
    delegate: Item {
        id: pad
        required property int index
        readonly property var modelData: pads.shown[index] ?? ({ name: "", code: -1, piece: -1, family: "" })
        width: pads.cellWidth
        height: pads.cellHeight

        AbstractButton {
            id: control
            readonly property bool lit: pads.flashed === pad.modelData.code
                || pads.editor.active.includes(pad.modelData.code)
            anchors.fill: parent
            anchors.margins: 3
            text: pad.modelData.name
            Accessible.name: text
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            onClicked: pads.strike(pad.modelData.code, pad.modelData.piece)
            background: Rectangle {
                radius: Theme.radiusSmall
                color: control.down ? Theme.pressed : control.lit ? Theme.accentWash : Theme.surface
                border.width: control.visualFocus || control.lit ? 2 : 1
                border.color: control.hovered || control.lit || control.visualFocus ? Theme.accentInk : Theme.line
            }
            contentItem: Column {
                topPadding: Math.max(0, (height - title.height - number.height) / 2)
                PlainLabel {
                    id: title
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    color: control.lit ? Theme.accentInk : Theme.ink
                    text: control.text
                    font.pixelSize: Theme.fontBody
                    elide: Text.ElideRight
                }
                PlainLabel {
                    id: number
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.inkSoft
                    text: pad.modelData.family + " · " + pad.modelData.code
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideRight
                }
            }
        }
    }
}
