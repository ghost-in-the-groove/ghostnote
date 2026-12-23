// SPDX-License-Identifier: AGPL-3.0-or-later
// The sign of a symbol, as symbol_table.hpp writes it: a glyph of the music
// font, a line icon, letters or a chord diagram, in one colour.
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    /// "g:" and the code point of a glyph, "i:" and a name in Icons, "p:" and a
    /// path, "d:" a chord diagram; letters in bold ("l:"), plain ("t:"),
    /// italic ("e:"), in a box ("b:") or under the bracket of an ending ("v:").
    property string sign
    property color color: Theme.ink
    /// The largest a glyph gets, and the side of an icon.
    property real limit: Theme.scaled(26)
    property real iconSide: Theme.scaled(20)
    /// The size of letters; one alone is larger.
    property real letters: Theme.scaled(12)

    readonly property string kind: sign.charAt(0)
    readonly property string body: sign.slice(2)

    implicitWidth: drawn.item ? drawn.item.implicitWidth : 0
    implicitHeight: drawn.item ? drawn.item.implicitHeight : 0

    Loader {
        id: drawn

        anchors.centerIn: parent
        sourceComponent: root.sign.length === 0 ? null
                         : root.kind === "g" ? glyph
                         : root.kind === "i" || root.kind === "p" ? line
                         : root.kind === "d" ? diagram : words
    }

    Component {
        id: glyph

        Item {
            readonly property real shrink: Math.min(1, root.limit / Math.max(1, inner.implicitWidth,
                                                                             inner.implicitHeight))

            implicitWidth: inner.implicitWidth * shrink
            implicitHeight: inner.implicitHeight * shrink

            MusicSymbol {
                id: inner

                anchors.centerIn: parent
                width: implicitWidth
                height: implicitHeight
                scale: parent.shrink
                // The kind can turn to a glyph a moment before its code comes.
                symbol: {
                    const code = parseInt(root.body, 16);
                    return isNaN(code) ? "" : String.fromCodePoint(code);
                }
                size: Theme.scaled(36)
                color: root.color
            }
        }
    }

    Component {
        id: line

        Icon {
            implicitWidth: root.iconSide
            implicitHeight: root.iconSide
            path: root.kind === "i" ? Icons[root.body] ?? "" : root.body
            color: root.color
            lineWidth: 1.7
        }
    }

    // Four strings, the nut and three fingers.
    Component {
        id: diagram

        Item {
            implicitWidth: root.iconSide
            implicitHeight: root.iconSide

            Shape {
                width: 24
                height: 24
                scale: parent.width / 24
                anchors.centerIn: parent
                preferredRendererType: Shape.CurveRenderer

                ShapePath {
                    strokeColor: root.color
                    strokeWidth: 1
                    fillColor: "transparent"

                    PathSvg { path: "M4 4V21M9.33 4V21M14.67 4V21M20 4V21M4 12.5H20M4 21H20" }
                }
                ShapePath {
                    strokeColor: root.color
                    strokeWidth: 2.8
                    fillColor: "transparent"

                    PathSvg { path: "M4 4H20" }
                }
                ShapePath {
                    strokeColor: "transparent"
                    fillColor: root.color

                    PathSvg {
                        path: "M7.3 16.8A2.7 2.7 0 1 1 1.9 16.8A2.7 2.7 0 1 1 7.3 16.8ZM12.03 16.8A2.7 2.7 0 1 1 6.63 16.8A2.7 2.7 0 1 1 12.03 16.8ZM17.37 8.4A2.7 2.7 0 1 1 11.97 8.4A2.7 2.7 0 1 1 17.37 8.4Z"
                    }
                }
            }
        }
    }

    Component {
        id: words

        Item {
            readonly property bool alone: root.body.length < 2
            readonly property bool boxed: root.kind === "b"
            readonly property bool ending: root.kind === "v"
            readonly property real room: boxed || ending ? Theme.scaled(3) : 0

            implicitWidth: text.implicitWidth + 2 * room
            implicitHeight: text.implicitHeight + (boxed ? 2 : 0)

            Text {
                id: text

                anchors.centerIn: parent
                text: root.body
                textFormat: Text.PlainText
                color: root.color
                font.pixelSize: root.kind === "e" ? (parent.alone ? root.letters + 4 : root.letters)
                                : root.kind === "l" && parent.alone ? root.letters + 3 : root.letters
                font.family: root.kind === "e" ? "Georgia" : Application.font.family
                font.italic: root.kind === "e"
                font.weight: root.kind === "t" ? Font.Normal
                             : root.kind === "e" && !parent.alone ? Font.DemiBold : Font.Bold
            }
            Rectangle {
                anchors.fill: parent
                visible: parent.boxed
                color: "transparent"
                radius: 2
                border.width: 1.5
                border.color: root.color
            }
            Rectangle {
                visible: parent.ending
                width: parent.width
                height: 1.5
                color: root.color
            }
            Rectangle {
                visible: parent.ending
                width: 1.5
                height: parent.height
                color: root.color
            }
        }
    }
}
