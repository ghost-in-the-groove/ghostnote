// SPDX-License-Identifier: AGPL-3.0-or-later
// The Effects tab folded to a line (ADR-0484): the channel, its volume, its
// effects to switch and to open, and its pan and sends, over a score that has
// all the window.
import QtQuick
import Ghostnote.App

ConsoleChannel {
    id: root

    readonly property EffectChainEditor editor: desk.editor
    readonly property int control: Theme.scaled(28)

    function walk(by: int) {
        const all = desk.tracks.concat(desk.buses);
        desk.chooseTrack(all[(all.indexOf(channel) + by + all.length) % all.length]);
    }

    channel: desk.channel
    objectName: "trackLine"

    Row {
        id: who
        x: 8
        height: parent.height
        spacing: 6
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: names.width
            height: root.control
            radius: Theme.radiusSmall
            color: Theme.hover
            Row {
                id: names
                ConsoleButton {
                    width: Theme.scaled(24)
                    height: root.control
                    path: Icons.chevronLeft
                    iconSize: 13
                    hint: qsTr("Previous track")
                    onClicked: root.walk(-1)
                }
                ConsoleButton {
                    id: title
                    objectName: "trackLineName"
                    width: root.width < Theme.scaled(700) ? Theme.scaled(100) : Theme.scaled(140)
                    height: root.control
                    path: root.desk.channelIcon(root.channel)
                    solid: root.track
                    iconSize: 15
                    iconInk: root.hue
                    text: root.desk.shortName(root.name, width - 32, textSize)
                    ink: Theme.ink
                    hint: qsTr("%1. Choose another channel").arg(root.name)
                    onClicked: root.desk.channelMenu(title)
                }
                ConsoleButton {
                    width: Theme.scaled(24)
                    height: root.control
                    path: Icons.chevronRight
                    iconSize: 13
                    hint: qsTr("Next track")
                    onClicked: root.walk(1)
                }
            }
        }
        ConsoleSwitches {
            visible: root.track && root.width > Theme.scaled(560)
            anchors.verticalCenter: parent.verticalCenter
            strip: root
            width: Theme.scaled(50)
            height: Theme.scaled(22)
        }
        ConsoleFader {
            visible: root.width > Theme.scaled(560)
            anchors.verticalCenter: parent.verticalCenter
            strip: root
            flat: true
            width: Theme.scaled(root.width > Theme.scaled(1000) ? 118 : 96)
            height: Theme.scaled(26)
        }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: root.control
            color: Theme.line
        }
    }
    // The chain: each its switch and its picture, with its name while it fits.
    ListView {
        id: chips
        readonly property bool worded: count * Theme.scaled(116) <= width
        x: who.x + who.width + 6
        height: parent.height
        width: Math.min(contentWidth, tail.x - x - add.width - 6)
        orientation: ListView.Horizontal
        spacing: 4
        clip: true
        interactive: contentWidth > width
        boundsBehavior: Flickable.StopAtBounds
        model: root.editor
        SidewaysWheel { view: chips }
        delegate: Item {
            id: chip
            required property int index
            required property int effectId
            required property string kind
            required property string name
            required property bool bypassed
            width: row.width
            height: chips.height
            Rectangle {
                width: row.width
                height: root.control
                anchors.verticalCenter: parent.verticalCenter
                radius: Theme.radiusSmall
                color: Theme.hover
                clip: true
                // How much of it there is.
                Rectangle {
                    readonly property real amount: root.inserts[chip.index]?.amount ?? -1
                    visible: amount >= 0
                    anchors.bottom: parent.bottom
                    width: parent.width * Math.max(0, amount)
                    height: 3
                    color: chip.bypassed ? Theme.faint : root.hue
                }
                Row {
                    id: row
                    ConsoleButton {
                        id: power
                        width: Theme.scaled(30)
                        height: root.control
                        path: Icons.power
                        iconSize: 14
                        checked: !chip.bypassed
                        tint: Theme.bar
                        background: Item {
                            Rectangle {
                                anchors.centerIn: parent
                                width: Theme.scaled(22)
                                height: Theme.scaled(20)
                                radius: Theme.radiusSmall
                                color: power.checked ? root.hue : power.hovered ? Theme.hover : "transparent"
                                border.width: power.visualFocus ? 2 : power.checked ? 0 : 1
                                border.color: power.visualFocus ? Theme.accentInk : Theme.faint
                            }
                        }
                        hint: chip.bypassed ? qsTr("Turn on %1").arg(chip.name) : qsTr("Turn off %1").arg(chip.name)
                        onClicked: root.editor.setBypassed(chip.index, !chip.bypassed)
                    }
                    ConsoleButton {
                        id: opener
                        objectName: "trackLineEffect" + chip.index
                        width: chips.worded ? Math.min(Theme.scaled(88), implicitWidth + 8) : Theme.scaled(30)
                        height: root.control
                        path: Icons.effect(chip.kind)
                        iconSize: 16
                        iconInk: chip.bypassed ? Theme.faint : Theme.inkSoft
                        text: chips.worded ? root.desk.briefOf(chip.kind, chip.name) : ""
                        ink: chip.bypassed ? Theme.inkSoft : Theme.ink
                        struck: chip.bypassed
                        hint: qsTr("%1: all its settings").arg(chip.name)
                        onClicked: {
                            root.editor.current = chip.index;
                            root.editor.openId = chip.effectId;
                            root.desk.openSheet();
                        }
                        Keys.onDeletePressed: root.editor.remove(chip.index)
                    }
                }
            }
        }
    }
    PlainLabel {
        id: none
        visible: root.editor.count === 0
        x: chips.x
        height: parent.height
        verticalAlignment: Text.AlignVCenter
        text: qsTr("No effects")
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
    }
    ConsoleButton {
        id: add
        objectName: "effectAdd"
        x: (none.visible ? none.x + none.width : chips.x + chips.width) + 4
        anchors.verticalCenter: parent.verticalCenter
        width: root.control
        height: root.control
        path: Icons.plus
        hint: qsTr("Add effect")
        enabled: root.editor.ready && !root.editor.full
        onClicked: root.desk.addAt(root.channel, add)
    }
    Row {
        id: tail
        x: parent.width - width - 8
        height: parent.height
        spacing: 4
        Loader {
            active: root.track && root.width > Theme.scaled(1000)
            visible: active
            anchors.verticalCenter: parent.verticalCenter
            sourceComponent: Row {
                spacing: 4
                ConsolePanBar {
                    strip: root
                    width: Theme.scaled(56)
                    height: Theme.scaled(26)
                }
                Repeater {
                    model: ["reverb", "delay"]
                    ConsoleSend {
                        strip: root
                        filled: true
                        brief: true
                        numeral: true
                        inset: 6
                        width: Theme.scaled(56)
                        height: Theme.scaled(26)
                    }
                }
            }
        }
        // The bar over it is gone: its buttons go on here.
        EffectsBar {
            anchors.verticalCenter: parent.verticalCenter
            desk: root.desk
            trailing: true
            worded: false
        }
    }
}
