// SPDX-License-Identifier: AGPL-3.0-or-later
// A staff header for the settings under the pointer. The marks to the right
// count pulses, never stand in for the notes of the score.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    required property int numerator
    required property int denominator
    required property int fifths
    required property int clef
    required property real bpm
    required property string beatSymbol
    required property string section
    property string detail
    property bool doubleBar: false
    property bool startRepeat: false
    property bool endRepeat: false
    property int simile: 0
    property bool pending: false
    readonly property real gap: Theme.scaled(7)
    readonly property color ink: pending ? Theme.accentInk : Theme.ink
    readonly property string clefGlyph: ["\uE050", "\uE062", "\uE05C", "\uE05C"][clef] ?? ""
    // Offset from the top line, in half staff spaces.
    readonly property var accidentalLines: {
        const flats = [4, 1, 5, 2, 6, 3, 7];
        const sharps = [0, 3, -1, 2, 5, 1, 4];
        const offset = [0, 2, 1, -1][clef] ?? 0;
        return (fifths < 0 ? flats : sharps).map(line => {
            const step = line + offset;
            return step < -1 ? step + 7 : step > 8 ? step - 7 : step;
        });
    }

    implicitHeight: Theme.scaled(84)
    color: Theme.surface
    radius: Theme.radiusCard
    border.color: pending ? Theme.accent : Theme.line
    clip: true
    Accessible.role: Accessible.StaticText
    Accessible.name: [section, detail, numerator + "/" + denominator, qsTr("%1 bpm").arg(bpm)]
                     .filter(value => value).join(", ")

    RowLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        anchors.topMargin: 7
        spacing: 6

        PlainLabel {
            Layout.fillWidth: true
            text: root.section
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            color: root.ink
        }
        PlainLabel {
            Layout.maximumWidth: root.width * 0.45
            visible: text.length > 0
            text: root.detail
            font.pixelSize: Theme.fontSmall
            color: Theme.accentInk
            elide: Text.ElideRight
        }
        MusicSymbol {
            symbol: root.beatSymbol
            size: Theme.scaled(17)
            color: root.ink
        }
        Label {
            text: "= " + root.bpm
            font.pixelSize: Theme.fontSmall
            color: root.ink
        }
    }

    Item {
        id: staff

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 12
        y: root.height - 6.5 * root.gap
        height: 4 * root.gap

        Repeater {
            model: 5
            Rectangle {
                required property int index
                y: root.gap * index
                height: 1
                width: staff.width
                color: Theme.faint
            }
        }
        Rectangle {
            width: root.startRepeat ? 3 : 1
            height: parent.height + 1
            color: root.ink
        }
        MusicSymbol {
            visible: root.startRepeat
            x: 5
            anchors.verticalCenter: parent.verticalCenter
            symbol: "\uE044"
            size: root.gap * 4
            color: root.ink
        }
        MusicSymbol {
            visible: root.clefGlyph.length > 0
            x: root.startRepeat ? 16 : 6
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: root.clef === 3 ? -root.gap : 0
            symbol: root.clefGlyph
            size: 4 * root.gap
            color: root.ink
        }
        Item {
            id: key

            x: (root.startRepeat ? 17 : 7) + (root.clefGlyph ? 3.8 * root.gap : 0)
            width: Math.abs(root.fifths) * 1.15 * root.gap
            height: parent.height
            Repeater {
                model: Math.min(7, Math.abs(root.fifths))
                MusicSymbol {
                    required property int index
                    x: index * 1.15 * root.gap
                    y: (root.accidentalLines[index] ?? 0) * root.gap / 2 - height / 2
                       - (root.fifths < 0 ? root.gap * 0.6 : 0)
                    symbol: root.fifths < 0 ? "\uE260" : "\uE262"
                    size: 4 * root.gap
                    color: root.ink
                }
            }
        }
        Column {
            id: meter

            x: key.x + key.width + 4
            anchors.verticalCenter: parent.verticalCenter
            Repeater {
                model: [root.numerator, root.denominator]
                Label {
                    required property int modelData
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: modelData
                    height: root.gap * 2
                    font.pixelSize: root.gap * 2
                    font.bold: true
                    color: root.ink
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
        Item {
            id: pulses

            x: meter.x + meter.width + 9
            width: Math.max(0, staff.width - x - (root.endRepeat ? 17 : 5))
            height: parent.height

            Repeater {
                model: root.simile ? 0 : Math.min(32, Math.max(0, root.numerator))
                Rectangle {
                    required property int index
                    readonly property real unit: pulses.width / Math.max(1, root.numerator)
                    x: unit * index + (unit - width) / 2
                    anchors.verticalCenter: parent.verticalCenter
                    height: root.gap * (index === 0 ? 2 : 1.1)
                    width: Math.min(unit * 0.6, root.gap * 0.65)
                    radius: width / 2
                    color: index === 0 ? Theme.accentInk : Theme.accent
                }
            }
            MusicSymbol {
                anchors.centerIn: parent
                visible: root.simile > 0
                symbol: root.simile === 2 ? "\uE501" : "\uE500"
                color: Theme.accentInk
                size: root.gap * 4
            }
        }
        MusicSymbol {
            visible: root.endRepeat
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            symbol: "\uE044"
            size: root.gap * 4
            color: root.ink
        }
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: 4
            visible: root.doubleBar || root.endRepeat
            width: 1
            height: parent.height + 1
            color: root.ink
        }
        Rectangle {
            anchors.right: parent.right
            width: root.endRepeat ? 3 : 1
            height: parent.height + 1
            color: root.ink
        }
    }
}
