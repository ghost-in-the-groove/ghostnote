// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel in the mixer beside the chain (ADR-0484): its name chooses it, and
// its fader, its mute and its solo are here; where there is height, its chain,
// its pan and its sends on a second line.
import QtQuick
import Ghostnote.App

ConsoleChannel {
    id: root

    required property var laid
    readonly property bool stacked: laid.stacked
    /// Too narrow for them: the console and the output have them.
    readonly property bool bare: laid.tiny
    readonly property int numberWidth: laid.tiny ? 0 : Theme.scaled(38)
    // Its name over its bar, one close under the other in a low row.
    readonly property int nameHeight: Math.min(Theme.scaled(18), Math.round(laid.row * 0.58))

    objectName: "trackRow" + channel
    opacity: quiet && !selected ? 0.62 : 1

    Rectangle {
        anchors.fill: parent
        anchors.bottomMargin: 1
        radius: Theme.radiusSmall
        color: root.selected ? Qt.tint(Theme.surface, Qt.alpha(root.hue, 0.16)) : over.hovered ? Theme.hover : "transparent"
        Rectangle {
            y: 2
            width: 3
            height: parent.height - 4
            radius: 1.5
            color: root.hue
        }
    }
    HoverHandler { id: over }
    ConsoleButton {
        id: title
        objectName: "trackSelect" + root.channel
        x: 6
        width: root.stacked ? root.width - x - 6 - root.numberWidth - (root.track && !root.bare ? switches.width + 6 : 0) : Theme.scaled(root.laid.cell > Theme.scaled(270) ? 106 : 92)
        height: root.stacked ? root.nameHeight : root.laid.twoLines ? root.height / 2 : root.height - 1
        implicitHeight: height
        small: true
        rounding: 3
        background: null
        contentItem: PlainLabel {
            padding: 0
            leftPadding: 5
            text: root.desk.shortName(root.name, title.width - 6, title.textSize)
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: title.textSize
            font.weight: root.selected ? Font.DemiBold : Font.Normal
            color: root.selected ? Theme.ink : title.hovered ? Theme.ink : Theme.inkSoft
            tells: false
        }
        textSize: Theme.fontSmall
        hint: root.name
        Accessible.name: root.name
        Accessible.selected: root.selected
        onTriggered: link => root.desk.chooseTrack(root.channel, link)
        Keys.onMenuPressed: root.desk.stripMenu(root.channel, title)
    }
    ConsoleFader {
        id: fader
        strip: root
        flat: true
        numberWidth: root.numberWidth
        numberLift: root.stacked ? (y - (root.height - y - height)) : 0
        x: root.stacked ? 10 : title.x + title.width + 4
        y: root.stacked ? title.height : root.laid.twoLines ? (root.height / 2 - height) / 2 + 2 : (root.height - height) / 2
        width: Math.max(20, (root.stacked && (!root.track || root.bare) ? root.width : switches.x) - x - 6)
        height: root.stacked ? Math.max(5, Math.min(Theme.scaled(12), root.height - title.height - 4)) : Theme.scaled(18)
    }
    ConsoleSwitches {
        id: switches
        strip: root
        x: root.width - Theme.scaled(46) - 6
        y: root.laid.twoLines ? (root.height / 2 - height) / 2 + 2 : (root.height - height) / 2
        width: Theme.scaled(46)
        height: Theme.scaled(20)
        visible: root.track && !root.bare
    }

    // ---- The second line -----------------------------------------------------------------------
    Loader {
        active: root.laid.twoLines && !root.stacked
        x: 11
        y: root.height / 2 + 1
        width: root.width - x - 6
        height: root.height / 2 - 5
        sourceComponent: Item {
            Row {
                spacing: 2
                height: parent.height
                Repeater {
                    // As many as go before the bars, the rest told by a number.
                    model: root.inserts.filter(e => !e.fader).slice(0, 5)
                    Icon {
                        required property var modelData
                        anchors.verticalCenter: parent.verticalCenter
                        width: 15
                        height: 15
                        path: Icons.effect(modelData.kind)
                        color: modelData.off ? Theme.faint : root.hue
                    }
                }
            }
            Loader {
                active: !root.track && root.channel !== -3
                x: fader.x - 11
                width: parent.width - x
                height: parent.height
                sourceComponent: ConsoleGlance {
                    strip: root
                    roomy: false
                }
            }
            Row {
                id: bars
                visible: root.track
                x: fader.x - 11
                height: parent.height
                spacing: 4
                readonly property real each: (parent.width - x - 8) / 3
                ConsolePanBar {
                    strip: root
                    width: bars.each
                    height: bars.height
                }
                Repeater {
                    model: root.track ? ["reverb", "delay"] : []
                    ConsoleSend {
                        strip: root
                        filled: true
                        brief: true
                        numeral: true
                        inset: 6
                        width: bars.each
                        height: bars.height
                    }
                }
            }
        }
    }
    DropArea {
        id: target
        anchors.fill: parent
        keys: ["consoleEffect"]
        onDropped: drop => root.desk.dropInsert(drop.source, root.channel, root.inserts.length)
        Rectangle {
            anchors.fill: parent
            visible: target.containsDrag
            color: "transparent"
            radius: Theme.radiusSmall
            border.width: 2
            border.color: root.hue
        }
    }
}
