// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel in the mixer beside the chain (ADR-0484): its name chooses it, and
// its fader, its mute and its solo are here; where there is height, its effects'
// pictures under its name. Its pan and its sends are in the output of the one
// chosen.
import QtQuick
import Ghostnote.App

ConsoleChannel {
    id: root

    required property var laid
    readonly property bool stacked: laid.stacked
    /// Too narrow for them: the console and the output have them.
    readonly property bool bare: laid.tiny
    /// Its instrument and its name on one line, with its fader beside.
    readonly property bool pictured: !stacked && !laid.lean
    readonly property int numberWidth: laid.tiny || laid.lean || laid.kind === "low" ? 0 : Theme.scaled(38)
    // Its name over its bar, one close under the other in a low row.
    readonly property int nameHeight: Math.min(Theme.scaled(18), Math.round(laid.row * 0.58))
    readonly property int margin: Math.max(0, Math.round((height - nameHeight - Theme.scaled(16)) / 2))

    objectName: "trackRow" + channel
    opacity: quiet && !selected ? 0.62 : 1

    Rectangle {
        /// It runs into the chain at its right, which is this channel's.
        readonly property bool joined: root.selected && root.laid.one && !root.laid.scrolls && root.laid.kind !== "side"
        width: parent.width + (joined ? 4 : 0)
        height: parent.height - 1
        radius: 7
        topRightRadius: joined ? 0 : radius
        bottomRightRadius: topRightRadius
        color: root.selected ? Theme.bar : over.hovered ? Qt.alpha(Theme.ink, 0.045) : "transparent"
        Rectangle {
            visible: root.selected || !root.pictured
            y: root.selected ? 0 : 5
            width: 3
            height: parent.height - 2 * y
            radius: 1.5
            color: root.hue
            opacity: root.selected ? 1 : 0.75
        }
    }
    HoverHandler { id: over }
    Icon {
        visible: root.pictured
        x: 9
        y: (root.height - height) / 2
        width: Theme.scaled(17)
        height: width
        path: root.pictured ? root.desk.channelIcon(root.channel) : ""
        solid: root.track
        color: root.hue
    }
    ConsoleButton {
        id: title
        objectName: "trackSelect" + root.channel
        x: root.pictured ? Theme.scaled(17) + 12 : 6
        y: root.stacked ? root.margin : 0
        width: root.stacked ? root.width - x - 6 - root.numberWidth - (root.track && !root.bare ? switches.width + 6 : 0)
                            : Theme.scaled(root.laid.lean ? 106 : root.laid.cell > Theme.scaled(290) ? 122 : root.laid.cell > Theme.scaled(270) ? 113 : 105) - x
        height: root.stacked ? root.nameHeight : root.height - 1
        implicitHeight: height
        small: true
        rounding: 3
        background: null
        contentItem: PlainLabel {
            padding: 0
            leftPadding: 5
            bottomPadding: chain.item && chain.item.width > 0 ? chain.item.height : 0
            text: root.desk.shortName(root.name, title.width - 6, title.textSize)
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: title.textSize
            font.weight: root.selected ? Font.DemiBold : Font.Normal
            color: Theme.ink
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
        // From the name, not from each other: a place and a size that ask one
        // another are a loop.
        readonly property int under: title.y + title.height - 1
        numberLift: root.stacked ? 2 * under + height - root.height : 0
        x: root.stacked ? 10 : title.x + title.width + 4
        y: root.stacked ? under : (root.height - height) / 2
        width: Math.max(20, (root.stacked && (!root.track || root.bare) ? root.width : switches.x) - x - 6)
        height: root.stacked ? Math.max(10, Math.min(Theme.scaled(16), root.height - under - 1)) : Theme.scaled(18)
    }
    ConsoleSwitches {
        id: switches
        strip: root
        plain: true
        x: root.width - Theme.scaled(46) - 6
        y: (root.height - height) / 2
        width: Theme.scaled(46)
        height: Theme.scaled(20)
        visible: root.track && !root.bare
    }

    // Its effects under its name: as many as go, in the order of the chain.
    Loader {
        id: chain
        active: root.laid.chained
        x: title.x + 5
        y: root.height / 2 + 2
        sourceComponent: Row {
            spacing: 4
            height: Theme.scaled(13)
            Repeater {
                model: root.inserts.filter(e => !e.fader).slice(0, 5)
                Icon {
                    required property var modelData
                    width: Theme.scaled(12)
                    height: Theme.scaled(13)
                    path: Icons.effect(modelData.kind)
                    color: modelData.off ? Theme.faint : Theme.inkSoft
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
