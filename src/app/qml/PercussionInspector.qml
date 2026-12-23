// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: inspector

    required property PercussionPane pane
    required property bool strip
    readonly property bool compact: !strip && height < Theme.scaled(322)
    readonly property bool shortPanel: !strip && height < Theme.scaled(230)
    readonly property bool list: !strip && pane.design === 1
    readonly property real margin: Theme.scaled(shortPanel ? 6 : compact ? 9 : 18)
    readonly property real headHeight: strip ? height : Theme.scaled(shortPanel ? 38 : compact ? 42 : 66)
    readonly property real patternHeight: !pane.showPattern ? 0
        : strip ? height : Theme.scaled(shortPanel ? 32 : compact ? 60 : height < Theme.scaled(384) ? 86 : 113)
    readonly property real captionHeight: strip || compact ? 0 : Theme.scaled(42)
    readonly property real gridHeight: Math.max(0, height - headHeight - captionHeight - patternHeight - margin)
    readonly property real trayWidth: Theme.scaled(244 + 136 * pane.options.length
        + (pane.showPattern ? 322 : 0))
    color: Theme.bar
    clip: true

    Rectangle {
        width: inspector.strip ? parent.width : 1
        height: inspector.strip ? 1 : parent.height
        color: Theme.line
    }
    Flickable {
        id: tray
        anchors.fill: parent
        contentWidth: inspector.strip ? Math.max(width, inspector.trayWidth) : width
        contentHeight: height
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.HorizontalFlick
        interactive: contentWidth > width
        ScrollBar.horizontal: Scroll { implicitHeight: 4; padding: 0 }
        Item {
            id: section
            anchors.horizontalCenter: parent.horizontalCenter
            width: inspector.strip ? inspector.trayWidth : inspector.width
            height: inspector.height

            Item {
                id: header
                width: inspector.strip ? Theme.scaled(230) : section.width
                height: inspector.headHeight
                Icon {
                    id: emblem
                    anchors.verticalCenter: parent.verticalCenter
                    x: inspector.margin
                    width: Theme.scaled(22)
                    height: width
                    path: inspector.pane.selected === 42 ? Icons.hiHat : Icons.drumShell
                    color: Theme.accentInk
                }
                Picker {
                    id: selector
                    objectName: "percussionPiece"
                    x: emblem.x + emblem.width
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(0, midi.x - x - 5)
                    height: Theme.toolSmall
                    takesFocus: false
                    font.pixelSize: inspector.compact || inspector.strip ? Theme.fontBody : Theme.fontTitle
                    font.weight: Font.DemiBold
                    model: inspector.pane.pieces.map(id => inspector.pane.pieceTitle(id))
                    currentIndex: inspector.pane.pieces.indexOf(inspector.pane.selected)
                    Accessible.name: qsTr("Piece")
                    onActivated: index => inspector.pane.selectPiece(inspector.pane.pieces[index])
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: selector.down ? Theme.pressed : selector.hovered ? Theme.hover : "transparent"
                        border.color: selector.visualFocus ? Theme.accentInk : "transparent"
                    }
                }
                PlainLabel {
                    id: midi
                    anchors.verticalCenter: parent.verticalCenter
                    x: listen.x - width - 8
                    color: Theme.inkSoft
                    text: qsTr("MIDI %1").arg(inspector.pane.catalog[inspector.pane.variation]?.midi
                                             ?? inspector.pane.variation)
                    font.pixelSize: Theme.fontSmall
                }
                IconButton {
                    id: listen
                    anchors.verticalCenter: parent.verticalCenter
                    x: header.width - width - inspector.margin
                    objectName: "percussionPreview"
                    implicitHeight: Theme.toolSmall + 2
                    implicitWidth: implicitHeight
                    padding: 6
                    iconPath: Icons.strokeListen
                    tip: qsTr("Preview without writing")
                    onClicked: inspector.pane.preview()
                }
                Rectangle {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    width: inspector.strip ? 1 : header.width
                    height: inspector.strip ? header.height : 1
                    color: Theme.line
                }
            }

            PlainLabel {
                visible: inspector.captionHeight > 0
                x: inspector.margin
                y: header.height + (inspector.captionHeight - height) / 2
                text: qsTr("Articulations").toUpperCase()
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
                font.letterSpacing: 1
            }
            Flickable {
                id: strokes
                readonly property int count: inspector.pane.options.length
                readonly property int columns: inspector.strip ? Math.max(1, count) : inspector.list ? 1 : 2
                readonly property int rows: Math.max(1, Math.ceil(count / columns))
                readonly property real gap: Theme.scaled(inspector.list ? 3 : inspector.compact ? 5 : 9)
                readonly property real cardWidth: Math.max(0, (width + gap) / columns - gap)
                readonly property real cardHeight: inspector.strip ? Theme.scaled(34)
                    : inspector.list ? Theme.scaled(inspector.shortPanel ? 28 : inspector.compact ? 31 : 38)
                    : Math.min(Theme.scaled(108), Math.max(Theme.scaled(inspector.compact ? 46 : 67),
                        (inspector.gridHeight + gap) / rows - gap))
                x: inspector.strip ? header.width + 14 : inspector.margin
                y: inspector.strip ? (section.height - cardHeight) / 2 : header.height + inspector.captionHeight
                width: inspector.strip ? Theme.scaled(136) * count : Math.max(0, section.width - 2 * x)
                height: inspector.strip ? cardHeight : inspector.gridHeight
                contentHeight: (cardHeight + gap) * rows - gap
                clip: true
                interactive: contentHeight > height
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                ScrollBar.vertical: Scroll { implicitWidth: 4; padding: 0 }
                Repeater {
                    model: inspector.pane.options.length
                    StrokeButton {
                        required property int index
                        pane: inspector.pane
                        order: index
                        code: pane.options[index]?.code ?? pane.variation
                        list: inspector.list
                        illustration: !list && !inspector.strip
                        x: (index % strokes.columns) * (strokes.cardWidth + strokes.gap)
                        y: Math.floor(index / strokes.columns) * (strokes.cardHeight + strokes.gap)
                        height: strokes.cardHeight
                        width: illustration && index === strokes.count - 1 && index % 2 === 0
                            ? strokes.width : strokes.cardWidth
                        onActiveFocusChanged: {
                            if (activeFocus)
                                strokes.contentY = Math.max(0, Math.min(y, strokes.contentHeight - strokes.height));
                        }
                    }
                }
            }
            Rectangle {
                visible: !inspector.strip && inspector.pane.showPattern
                y: section.height - inspector.patternHeight
                width: section.width
                height: 1
                color: Theme.line
            }
            PercussionPattern {
                pane: inspector.pane
                strip: inspector.strip || inspector.shortPanel
                visible: pane.showPattern
                x: inspector.strip ? strokes.x + strokes.width + 16 : inspector.margin
                width: Math.max(0, section.width - x - inspector.margin)
                height: Math.max(0, inspector.patternHeight - (inspector.strip ? 0 : Math.min(32, 2 * inspector.margin)))
                y: section.height - inspector.patternHeight + (inspector.patternHeight - height) / 2
            }
        }
    }
}
