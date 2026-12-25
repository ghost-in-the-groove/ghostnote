// SPDX-License-Identifier: AGPL-3.0-or-later
// The pieces of a kit, or of a table of hand percussion, as pads (ADR-0497):
// the usual ones of the kind the track is, and the others it plays.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Flickable {
    id: root

    required property PercussionPane pane
    readonly property bool hand: pane.editor.padsFirst
    readonly property var usual: {
        if (!hand)
            return [49, 57, 51, 55, 50, 47, 43, 56, 42, 38, 36, 44, 52, 45, 35, 54];
        const small = [70, 75, 54, 39, 81, 69, 82, 56];
        const played = pane.editor.strokes.filter(row => row.used).map(row => pane.targetOf(row.code));
        return played.length > 0 && played.every(piece => small.includes(piece)) ? small
             : [63, 64, 60, 61, 65, 66, 56, 70, 75, 54, 82, 39];
    }
    readonly property var pieces: {
        const all = Array.from(usual);
        for (const row of pane.editor.strokes) {
            const piece = pane.targetOf(row.code);
            if (row.used && !all.includes(piece))
                all.push(piece);
        }
        return all;
    }
    readonly property int count: pieces.length
    readonly property int columns: Math.min(hand ? 4 : 6, width < Theme.scaled(334) ? 3 : width < Theme.scaled(495) ? 4 : 6)
    readonly property int rows: Math.max(1, Math.ceil(count / columns))
    readonly property bool dense: height < rows * Theme.scaled(36) + 11
    readonly property real gap: dense ? 4 : 6
    readonly property real padHeight: Math.max(Theme.scaled(24), Math.min(Theme.scaled(99),
        Math.floor((height - (dense ? 8 : 17) - gap * (rows - 1)) / rows)))
    readonly property real padWidth: Math.max(Theme.scaled(65),
        Math.min(hand ? Math.min(Theme.scaled(202), Math.max(Theme.scaled(128), padHeight * 2.7))
                      : Math.min(Theme.scaled(225), Math.max(Theme.scaled(176), padHeight * 3.85)),
                 Math.floor((width - 16 - (columns - 1) * gap) / columns)))
    readonly property bool roomy: padHeight >= Theme.scaled(54) && padWidth >= Theme.scaled(89)

    objectName: "percussionPads"
    contentWidth: width
    contentHeight: rows * (padHeight + gap) - gap + 15
    boundsBehavior: Flickable.StopAtBounds
    interactive: contentHeight > height
    clip: true
    ScrollBar.vertical: Scroll {}

    // By their place: a stroke written leaves each pad where it was, with the
    // keyboard.
    Repeater {
        model: root.count

        AbstractButton {
            id: pad

            required property int index
            readonly property int piece: root.pieces[index] ?? -1
            readonly property bool lit: root.pane.litPieces.includes(piece)
            readonly property bool upcoming: !lit && root.pane.nextPieces.includes(piece)
            /// The stroke that sounds on it, or the plain one.
            readonly property int stroke: root.pane.editor.active.find(code => root.pane.targetOf(code) === piece) ?? piece
            readonly property color words: lit ? "#191623" : "#f6f7fc"

            objectName: "percussionPad" + piece
            x: (root.width - root.columns * (root.padWidth + root.gap) + root.gap) / 2
               + (index % root.columns) * (root.padWidth + root.gap)
            y: (root.dense ? 2 : 6) + Math.floor(index / root.columns) * (root.padHeight + root.gap)
            width: root.padWidth
            height: root.padHeight
            text: lit && stroke !== piece ? root.pane.editor.label(stroke) : root.pane.pieceTitle(piece)
            padding: 3
            Accessible.name: text + " · MIDI " + piece
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            onClicked: root.pane.play(piece)

            HoverHandler { cursorShape: Qt.PointingHandCursor }

            background: Item {
                Rectangle {
                    y: 3
                    width: parent.width
                    height: parent.height
                    radius: Theme.scaled(8)
                    color: "#111119"
                }
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.scaled(8)
                    color: root.pane.lit
                    gradient: pad.lit ? null : plain
                    border.width: pad.visualFocus ? 2.5 : 1.5
                    border.color: pad.visualFocus ? "#ffffff" : pad.lit ? root.pane.lit
                                : pad.upcoming ? root.pane.next : pad.hovered ? "#8a8ca0" : "#4f5060"
                }
                Gradient {
                    id: plain

                    GradientStop { position: 0; color: "#323441" }
                    GradientStop { position: 1; color: "#171923" }
                }
                Rectangle {
                    visible: root.roomy
                    x: Theme.scaled(8)
                    y: Theme.scaled(6)
                    width: Theme.scaled(14)
                    height: 3
                    radius: 1.5
                    color: pad.lit ? pad.words : root.pane.lit
                }
            }
            contentItem: Item {
                Column {
                    anchors.centerIn: parent
                    width: parent.width
                    spacing: 2

                    PlainLabel {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: pad.text
                        color: pad.words
                        font.pixelSize: Math.max(Theme.scaled(10), Math.min(Theme.scaled(16), Math.min(root.padWidth / 8.5, root.padHeight * 0.33)))
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    PlainLabel {
                        visible: root.roomy
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        tells: false
                        text: "MIDI " + pad.piece
                        color: pad.words
                        opacity: 0.8
                        font.pixelSize: Theme.fontCaption
                    }
                }
            }
        }
    }
}
