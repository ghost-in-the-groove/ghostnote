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
    readonly property bool sideOpen: track && desk.sidesVisible && desk.sideTracks.includes(channel)
    readonly property int sideId: {
        const saved = desk.sideEffects[channel];
        return saved === 0 || inserts.some(e => e.effectId === saved) ? saved : inserts[0]?.effectId ?? 0;
    }
    readonly property int sendHeight: !desk.sendsShown ? 0 : Math.min(room, tiny ? 28 : 52)
    readonly property bool tiny: height < Theme.scaled(185)
    readonly property int cap: tiny ? 19 : 24
    readonly property int foot: tiny ? 0 : cap
    readonly property real room: Math.max(0, height - cap - foot)
    readonly property bool mixing: desk.mixShown
    readonly property real mixHeight: !mixing ? 0 : sideOpen || !desk.effectsShown ? Math.max(0, room - sendHeight)
        : tiny ? Math.min(room, track && room >= 125 ? 72 : 42)
        : Math.min(room * 0.64, Math.max(Math.min(110, room * 0.55), room * 0.46))
    // A return's fader is kept in an effect of its chain, which is no insert to switch.
    readonly property var switched: inserts.filter(e => !e.fader)
    readonly property bool allOff: switched.length > 0 && switched.every(e => e.off)
    property var mix: ({})
    /// The chain's effects; `rows` has the same, one row each.
    property var inserts: []
    property real gain: 0
    /// What the hand does to this channel's mix (ChannelMix).
    readonly property alias hand: channelMix

    objectName: "consoleChannel" + channel
    color: Qt.tint(track ? Theme.bar : Theme.surface, Qt.alpha(hue, selected ? 0.13 : linked ? 0.09 : 0.035))
    clip: true
    function updateChannel() {
        if (!live || !desk)
            return;
        const next = desk.backend.inserts(channel);
        if (next.length !== inserts.length || next.some((e, i) => e.effectId !== inserts[i].effectId
                || e.off !== inserts[i].off || e.kind !== inserts[i].kind)) {
            inserts = next;
            syncRows(next);
        }
        if (track)
            mix = desk.backend.channelMix(channel);
        else
            gain = channelMix.returnGain(channel);
    }
    // Only what changed: an insert that stays keeps the keyboard, the hand on
    // it and its menu.
    function syncRows(next: var) {
        for (let i = rows.count - 1; i >= 0; --i) {
            const id = rows.get(i).effectId;
            if (!next.some(e => e.effectId === id))
                rows.remove(i);
        }
        for (let i = 0; i < next.length; ++i) {
            const row = {effectId: next[i].effectId, kind: next[i].kind, name: next[i].name, off: next[i].off};
            let at = i;
            while (at < rows.count && rows.get(at).effectId !== row.effectId)
                ++at;
            if (at === rows.count) {
                rows.insert(i, row);
            } else {
                if (at !== i)
                    rows.move(at, i, 1);
                rows.set(i, row);
            }
        }
    }
    /// The keyboard to the insert at `row`, or the last one; with none, to the
    /// panel.
    function focusInsert(row: int) {
        const item = stackedInserts.itemAt(Math.min(row, stackedInserts.count - 1));
        if (item)
            item.takeKeyboard();
        else
            desk.keyboardRest.forceActiveFocus();
    }
    function revealInsert(item: Item) {
        Qt.callLater(() => {
            if (item && sideOpen)
                rackBar.show(item);
        });
    }
    // Written into the automation while it is armed, kept in the mix otherwise.
    function change(field: string, value: real) {
        if (desk.writeControl(channel, field, value, true))
            channelMix.cancel();
        else
            channelMix.commit(field, value);
    }
    ListModel { id: rows }
    ChannelMix {
        id: channelMix
        document: root.desk.editor.document
        channel: root.channel
        linked: root.desk.linked
    }
    Component.onCompleted: updateChannel()
    onChannelChanged: {
        if (rack)
            rack.contentY = 0;
        updateChannel();
    }
    onLiveChanged: updateChannel()
    onSideOpenChanged: {
        if (rack)
            rack.contentY = 0;
    }
    Connections {
        target: root.desk.backend
        function onChanged() { root.updateChannel(); }
    }
    Connections {
        target: root.desk
        function onWritingStopped() {
            if (root.channel === root.desk.channel)
                channelMix.rebound();
        }
    }

    // Blank areas select the part. Controls above this area take their own gestures.
    ConsoleButton {
        anchors.fill: parent
        hint: root.name
        background: Rectangle {
            color: parent.hovered ? Theme.hover : "transparent"
            border.width: parent.visualFocus ? 2 : 0
            border.color: root.hue
        }
        onTriggered: link => root.desk.chooseTrack(root.channel, link)
    }
    Rectangle { width: 1; height: parent.height; color: Theme.line }
    Rectangle { width: parent.width; height: 2; color: root.hue }
    ConsoleButton {
        id: title
        objectName: "consoleSelect" + root.channel
        y: 2
        height: root.cap - 2
        width: parent.width - bypass.width - drawer.width - chain.width
        small: true
        text: root.sideOpen ? String(root.channel + 1).padStart(2, "0") + "  " + root.name
            : root.tiny ? root.name : root.track ? String(root.channel + 1).padStart(2, "0") : root.channel === -3 ? "OUT" : "FX " + (-root.channel)
        solid: root.track
        path: root.tiny ? "" : root.track ? Icons.instrument(root.mix.icon ?? "") : root.channel === -3 ? Icons.sound : Icons.rigOutput
        checked: root.selected || root.linked
        tint: root.hue
        hint: root.track ? qsTr("%1 · Ctrl+click to link channels · Right-click to change icon").arg(root.name) : root.name
        onTriggered: link => root.desk.chooseTrack(root.channel, link)
        Keys.onMenuPressed: root.desk.editIcon(root.channel, title)
        TapHandler {
            acceptedButtons: Qt.RightButton
            enabled: root.track
            onTapped: root.desk.editIcon(root.channel, title)
        }
    }
    ConsoleButton {
        id: drawer
        objectName: "consoleDrawer" + root.channel
        anchors.right: parent.right
        y: 2
        small: true
        width: root.track ? 19 : 0
        visible: root.track
        height: title.height
        tint: root.hue
        path: Icons.chevronRight
        contentItem.rotation: root.sideOpen ? 180 : 0
        checked: root.sideOpen
        hint: root.sideOpen ? qsTr("Fold effects for %1 (R)").arg(root.name)
                            : qsTr("Show effects beside %1 (R)").arg(root.name)
        onClicked: root.desk.toggleSide(root.channel)
    }
    ConsoleButton {
        id: chain
        anchors.right: drawer.left
        y: 2
        height: title.height
        width: root.sideOpen ? 23 : 0
        visible: root.sideOpen
        small: true
        path: Icons.rig
        hint: qsTr("Open chain")
        onClicked: {
            root.desk.select(root.channel);
            root.desk.changeMode(1);
        }
    }
    ConsoleButton {
        id: bypass
        anchors.right: chain.left
        y: 2
        width: 22
        height: title.height
        small: true
        text: "FX"
        hint: root.allOff ? qsTr("Enable chain") : qsTr("Bypass chain")
        checked: enabled && !root.allOff
        tint: root.hue
        enabled: root.switched.length > 0
        struck: root.allOff
        onClicked: root.desk.backend.bypass(root.channel, !root.allOff)
    }

    Rectangle {
        visible: root.sideOpen
        x: root.desk.pitch
        y: root.cap
        width: root.sideOpen ? root.desk.sideWidth : 0
        height: root.room
        color: Theme.bar
        border.color: Qt.alpha(root.hue, 0.35)
    }
    Flickable {
        id: rack
        x: root.sideOpen ? root.desk.pitch + 5 : 4
        y: root.cap + 1
        width: Math.max(0, parent.width - x - 4)
        visible: root.desk.effectsShown
        height: Math.max(0, root.room - (root.sideOpen ? 0 : root.mixHeight + root.sendHeight) - 2)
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
                height: Math.max(implicitHeight, rack.height)
                ConsoleButton {
                    visible: root.sideOpen
                    width: parent.width
                    height: 23
                    small: true
                    path: Icons.knob
                    text: qsTr("Effects") + "  " + root.inserts.length + "   +"
                    hint: qsTr("Add effect to %1").arg(root.name)
                    enabled: root.inserts.length < root.desk.editor.most
                    onClicked: root.desk.addAt(root.channel, this)
                }
                Repeater {
                    id: stackedInserts
                    model: effects.visible ? rows : []
                    ConsoleInsert {
                        required property int index
                        required property int effectId
                        required property string kind
                        required property string name
                        required property bool off
                        strip: root
                        row: index
                        effect: ({effectId: effectId, kind: kind, name: name, off: off})
                        width: effects.width
                    }
                }
                ConsoleButton {
                    width: parent.width
                    height: root.tiny ? 17 : 21
                    small: true
                    text: root.sideOpen ? qsTr("Add effect") : ""
                    path: Icons.plus
                    hint: qsTr("Add effect to %1").arg(root.name)
                    enabled: root.inserts.length < root.desk.editor.most
                    onClicked: root.desk.addAt(root.channel, this)
                }
            }
        }
        ScrollBar.vertical: Scroll {
            id: rackBar
            implicitWidth: 4
            padding: 0
        }
    }
    Grid {
        id: sends
        x: 4
        y: root.cap + (root.sideOpen ? 0 : Math.max(0, root.room - root.mixHeight - root.sendHeight))
        columns: root.tiny ? 2 : 1
        columnSpacing: root.tiny ? 2 : 0
        width: root.desk.pitch - 8
        height: root.sendHeight
        clip: true
        visible: root.desk.sendsShown
        Repeater {
            model: root.track && sends.visible ? ["reverb", "delay"] : []
            ConsoleSlider {
                id: send
                required property string modelData
                readonly property string title: modelData === "reverb" ? qsTr("Reverb") : qsTr("Delay")
                objectName: "consoleSend" + root.channel + "_" + modelData
                width: (sends.width - sends.columnSpacing) / sends.columns
                height: root.tiny ? 28 : 26
                tint: root.hue
                inset: root.tiny ? 1 : 3
                label: root.tiny ? (modelData === "reverb" ? "R" : "D") : title
                readoutWidth: root.tiny ? Math.round(width * 0.69) : width * 0.42
                focusPolicy: Qt.TabFocus
                stored: root.mix[modelData] ?? 0
                document: channelMix.document
                Accessible.name: root.name + " · " + title
                ToolTip.visible: hovered && !amount.hovered && !pressed
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: title
                onHeard: at => root.desk.writeControl(root.channel, modelData, at, false)
                onKept: at => root.change(modelData, at)
                onDropped: root.desk.dropControl()
                onMenuRequested: root.desk.automate(root.channel, modelData + "-send")
                Connections {
                    target: channelMix
                    function onRebound() {
                        send.drop();
                        amount.editing = false;
                    }
                }
                MixValue {
                    id: amount
                    anchors.right: parent.right
                    anchors.rightMargin: send.inset
                    width: send.readoutWidth
                    height: send.textHeight
                    horizontalAlignment: Text.AlignRight
                    tint: send.tint
                    value: send.value
                    Accessible.name: send.Accessible.name + " " + text
                    ToolTip.text: qsTr("Send (%)")
                    onCommit: v => root.change(send.modelData, v)
                    onMenuRequested: send.menuRequested()
                }
            }
        }
        ConsoleButton {
            visible: !root.track
            width: parent.width
            height: root.sendHeight
            small: true
            path: root.channel === -3 ? Icons.sound : Icons.rigOutput
            text: root.channel === -3 ? "1 + 2" : qsTr("Inputs")
            hint: root.channel === -3 ? qsTr("Stereo out") : qsTr("Find tracks feeding this return")
            onClicked: root.desk.findChannels(root.channel)
        }
    }
    Item {
        x: 4
        y: root.height - root.foot - height
        width: root.desk.pitch - 8
        height: root.mixHeight
        visible: root.mixing
        Loader {
            id: balance
            width: parent.width
            height: active ? 35 : 0
            active: root.track && root.mixHeight >= (root.tiny ? 65 : 86)
            sourceComponent: ConsolePan { strip: root }
        }
        Row {
            id: switches
            y: balance.height
            spacing: 2
            width: root.tiny ? 36 : parent.width
            height: root.track && root.mixHeight >= 36 ? 20 : 0
            visible: height > 0
            Repeater {
                model: ["mute", "solo"]
                ConsoleButton {
                    required property string modelData
                    small: true
                    width: (switches.width - switches.spacing) / 2
                    height: switches.height
                    text: modelData === "solo" ? "S" : "M"
                    checked: root.mix[modelData] ?? false
                    tint: modelData === "solo" ? Theme.solo : Theme.dangerInk
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: parent.checked ? Qt.alpha(parent.tint, 0.3)
                            : parent.hovered ? Theme.pressed : Theme.hover
                        border.color: parent.visualFocus ? Theme.accentInk : "transparent"
                    }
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
            y: root.tiny ? balance.height : switches.y + switches.height + 2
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
            path: root.sideOpen ? Icons.instrument(root.mix.icon ?? "") : ""
            solid: root.sideOpen
            Keys.onMenuPressed: root.desk.editIcon(root.channel, footer)
            TapHandler {
                acceptedButtons: Qt.RightButton
                enabled: root.track
                onTapped: root.desk.editIcon(root.channel, footer)
            }
            hint: title.hint
            checked: root.selected || root.linked
            tint: root.hue
            onTriggered: link => root.desk.chooseTrack(root.channel, link)
        }
        Rectangle { width: parent.width; height: 3; color: root.hue; anchors.bottom: parent.bottom }
    }
}
