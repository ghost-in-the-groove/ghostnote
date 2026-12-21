// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property var desk
    required property int channel
    property bool live: true
    readonly property bool track: channel >= 0
    readonly property string point: track ? "track:" + channel : channel === -1 ? "reverb" : channel === -2 ? "delay" : "master"
    readonly property color hue: desk.hue(channel)
    readonly property bool selected: desk.channel === channel
    readonly property bool linked: desk.linked.includes(channel)
    readonly property string name: desk.nameOf(channel)
    readonly property bool tiny: height < Theme.scaled(185)
    readonly property int cap: tiny ? 19 : 24
    readonly property int foot: tiny ? 0 : cap
    readonly property real room: Math.max(0, height - cap - foot)
    readonly property bool mixing: desk.mixShown
    readonly property real mixHeight: !mixing ? 0 : tiny ? Math.min(room, 42) : !desk.effectsShown && !desk.sendsShown ? room
        : Math.min(room * 0.64, Math.max(Math.min(110, room * 0.55), room * 0.46))
    readonly property bool allOff: inserts.length > 0 && inserts.every(e => e.off)
    property var mix: ({})
    property var inserts: []
    property real gain: 0

    objectName: "consoleChannel" + channel
    color: Qt.tint(track ? Theme.bar : Theme.surface, Qt.alpha(hue, selected ? 0.13 : linked ? 0.09 : 0.035))
    clip: true
    function updateChannel() {
        if (!live || !desk)
            return;
        const next = desk.backend.inserts(channel);
        if (next.length !== inserts.length || next.some((e, i) => e.effectId !== inserts[i].effectId
                || e.off !== inserts[i].off || e.kind !== inserts[i].kind))
            inserts = next;
        if (track)
            mix = desk.backend.channelMix(channel);
        else
            gain = desk.backend.returnGain(channel);
    }
    function change(field: string, value: real) {
        if (!desk.writeControl(channel, field, value, true))
            desk.backend.mix(channel, desk.linked, field, value);
    }
    Component.onCompleted: updateChannel()
    onChannelChanged: {
        if (rack)
            rack.contentY = 0;
        updateChannel();
    }
    onLiveChanged: updateChannel()
    Connections {
        target: root.desk.backend
        function onChanged() { root.updateChannel(); }
    }

    Rectangle { width: 1; height: parent.height; color: Theme.line }
    Rectangle { width: parent.width; height: 2; color: root.hue }
    ConsoleButton {
        id: title
        y: 2
        height: root.cap - 2
        width: parent.width - bypass.width
        small: true
        text: root.tiny ? root.name : root.track ? String(root.channel + 1).padStart(2, "0") : root.channel === -3 ? "OUT" : "FX " + (-root.channel)
        solid: root.track
        path: root.tiny ? "" : root.track ? Icons.instrument(root.mix.icon ?? "") : root.channel === -3 ? Icons.sound : Icons.rigOutput
        checked: root.selected || root.linked
        tint: root.hue
        hint: root.track ? qsTr("%1 · Ctrl+click to link channels · Right-click to change icon").arg(root.name) : root.name
        onTriggered: link => root.desk.select(root.channel, link)
        Keys.onMenuPressed: root.desk.editIcon(root.channel, title)
        TapHandler {
            acceptedButtons: Qt.RightButton
            enabled: root.track
            onTapped: root.desk.editIcon(root.channel, title)
        }
    }
    ConsoleButton {
        id: bypass
        anchors.right: parent.right
        y: 2
        width: 28
        height: title.height
        small: true
        text: "FX"
        hint: root.allOff ? qsTr("Enable chain") : qsTr("Bypass chain")
        checked: enabled && !root.allOff
        tint: root.hue
        enabled: root.inserts.length > 0
        struck: root.allOff
        onClicked: root.desk.backend.bypass(root.channel, !root.allOff)
    }

    Flickable {
        id: rack
        x: 4
        y: root.cap + 1
        width: parent.width - 8
        height: Math.max(0, root.room - root.mixHeight - 2)
        contentHeight: stack.height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        DropArea {
            width: stack.width
            height: effects.height
            visible: effects.visible
            z: -1
            keys: ["consoleEffect"]
            onDropped: drop => {
                const src = drop.source;
                root.desk.dropInsert(src, root.channel, root.inserts.length);
            }
            Rectangle { width: parent.width; height: 2; anchors.bottom: parent.bottom; color: root.hue; visible: parent.containsDrag }
        }
        Column {
            id: stack
            width: rack.width
            spacing: 2
            Column {
                id: effects
                width: parent.width
                spacing: 2
                visible: root.desk.effectsShown
                height: Math.max(implicitHeight, rack.height - (sends.visible ? sends.height + 2 : 0))
                Repeater {
                    model: effects.visible ? root.inserts : []
                    ConsoleInsert {
                        required property int index
                        required property var modelData
                        strip: root
                        row: index
                        effect: modelData
                        width: effects.width
                    }
                }
                ConsoleButton {
                    width: parent.width
                    height: root.tiny ? 17 : 21
                    small: true
                    path: Icons.plus
                    hint: qsTr("Add effect to %1").arg(root.name)
                    enabled: root.inserts.length < root.desk.editor.most
                    onClicked: root.desk.addAt(root.channel, this)
                }
            }
            Grid {
                id: sends
                columns: root.tiny ? 2 : 1
                width: parent.width
                visible: root.desk.sendsShown
                Repeater {
                    model: root.track && sends.visible ? ["reverb", "delay"] : []
                    Item {
                        id: send
                        required property string modelData
                        width: sends.width / sends.columns
                        height: root.tiny ? 28 : 32
                        PlainLabel {
                            width: parent.width * 0.55
                            height: 16
                            padding: 0
                            verticalAlignment: Text.AlignVCenter
                            text: root.tiny ? (send.modelData === "reverb" ? "R" : "D")
                                  : send.modelData === "reverb" ? qsTr("Reverb") : qsTr("Delay")
                            font.pixelSize: Theme.fontCaption
                            elide: Text.ElideRight
                            color: Theme.inkSoft
                        }
                        MixValue {
                            width: parent.width * (root.tiny ? 0.76 : 0.48)
                            height: 16
                            anchors.right: parent.right
                            tint: Theme.accentInk
                            value: level.value
                            Accessible.name: send.modelData
                            ToolTip.text: qsTr("Send (%)")
                            onCommit: v => root.change(send.modelData, v)
                            onMenuRequested: root.desk.automate(root.channel, send.modelData + "-send")
                        }
                        Fader {
                            id: level
                            y: 16
                            height: root.tiny ? 12 : 16
                            width: parent.width - (root.tiny ? 3 : 0)
                            value: root.mix[send.modelData] ?? 0
                            tip: send.modelData
                            tint: Theme.accentInk
                            onMoved: {
                                if (pressed)
                                    root.desk.writeControl(root.channel, send.modelData, value, false);
                            }
                            onReleased: root.change(send.modelData, value)
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: root.desk.automate(root.channel, send.modelData + "-send")
                            }
                        }
                    }
                }
                ConsoleButton {
                    visible: !root.track
                    width: parent.width
                    height: root.tiny ? 28 : 64
                    small: true
                    path: root.channel === -3 ? Icons.sound : Icons.rigOutput
                    text: root.channel === -3 ? "1 + 2" : qsTr("Inputs")
                    hint: root.channel === -3 ? qsTr("Stereo out") : qsTr("Find tracks feeding this return")
                    onClicked: root.desk.findChannels(root.channel)
                }
            }
        }
        ScrollBar.vertical: ScrollBar { width: 4 }
    }
    Item {
        x: 4
        y: root.height - root.foot - height
        width: parent.width - 8
        height: root.mixHeight
        visible: root.mixing
        Row {
            id: balance
            visible: root.track && !root.tiny && root.mixHeight >= 91
            height: visible ? 22 : 0
            width: parent.width
            Fader {
                id: panFader
                width: parent.width * 0.55
                height: parent.height
                from: -1
                centred: true
                value: root.mix.pan ?? 0
                tint: root.hue
                tip: qsTr("Pan")
                onMoved: {
                    if (pressed) {
                        root.desk.editor.document.previewTrackMix(root.channel, root.mix.volume, value);
                        root.desk.writeControl(root.channel, "pan", value, false);
                    }
                }
                onReleased: root.change("pan", value)
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: root.desk.automate(root.channel, "pan")
                }
            }
            MixValue {
                width: parent.width - panFader.width
                height: parent.height
                pan: true
                tint: root.hue
                value: panFader.value
                onCommit: v => root.change("pan", v)
                onMenuRequested: root.desk.automate(root.channel, "pan")
            }
        }
        Row {
            id: switches
            y: balance.height
            width: root.tiny ? 36 : parent.width
            height: root.track && root.mixHeight >= 36 ? 20 : 0
            visible: height > 0
            Repeater {
                model: ["mute", "solo"]
                ConsoleButton {
                    required property string modelData
                    small: true
                    width: switches.width / 2
                    height: switches.height
                    text: modelData === "solo" ? "S" : "M"
                    checked: root.mix[modelData] ?? false
                    tint: modelData === "solo" ? Theme.solo : Theme.dangerInk
                    hint: modelData === "solo" ? qsTr("Solo · Ctrl+click to clear or recall solos") : qsTr("Mute")
                    onTriggered: link => {
                        if (link && modelData === "solo")
                            root.desk.backend.toggleSolos();
                        else
                            root.change(modelData, checked ? 0 : 1);
                    }
                }
            }
        }
        Loader {
            y: root.tiny ? 0 : switches.y + switches.height + 2
            width: parent.width
            height: Math.max(0, parent.height - y)
            active: root.mixing
            sourceComponent: ConsoleFader { strip: root }
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: root.foot
        visible: !root.tiny
        color: Qt.alpha(root.hue, root.selected || root.linked ? 0.32 : 0.13)
        ConsoleButton {
            id: footer
            anchors.fill: parent
            small: true
            text: root.name
            Keys.onMenuPressed: root.desk.editIcon(root.channel, footer)
            TapHandler {
                acceptedButtons: Qt.RightButton
                enabled: root.track
                onTapped: root.desk.editIcon(root.channel, footer)
            }
            hint: title.hint
            checked: root.selected || root.linked
            tint: root.hue
            onTriggered: link => root.desk.select(root.channel, link)
        }
        Rectangle { width: parent.width; height: 3; color: root.hue; anchors.bottom: parent.bottom }
    }
}
