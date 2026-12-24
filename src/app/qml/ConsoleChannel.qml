// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel of the console without a column of its own: what the fader, the pan
// and the sends of it read and write (`strip`), for a row of the mixer, the
// output of a track and the panel folded to a line (ADR-0484).
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property var desk
    required property int channel
    readonly property bool track: channel >= 0
    readonly property string point: track ? "track:" + channel : channel === -1 ? "reverb" : channel === -2 ? "delay" : "master"
    readonly property color hue: desk.hue(channel)
    readonly property string name: desk.nameOf(channel)
    readonly property bool selected: desk.channel === channel
    readonly property bool quiet: track && ((mix.mute ?? false) || (desk.backend.soloing && !(mix.solo ?? false)))
    readonly property bool live: visible
    readonly property bool tiny: false
    readonly property bool lit: selected
    readonly property ConsolePlan plan: desk.plan
    property var mix: ({})
    property var inserts: []
    property real gain: 0
    readonly property alias hand: channelMix

    function follow() {
        if (!live)
            return;
        inserts = desk.backend.inserts(channel);
        // Not `track`, which may still be the last channel's here.
        if (channel >= 0)
            mix = desk.backend.channelMix(channel);
        else
            gain = channelMix.returnGain(channel);
    }
    // Written into the automation while it is armed, kept in the mix otherwise.
    function change(field: string, value: real) {
        if (desk.writeControl(channel, field, value, true))
            channelMix.cancel();
        else
            channelMix.commit(field, value);
    }
    Component.onCompleted: follow()
    onChannelChanged: follow()
    onLiveChanged: follow()
    ChannelMix {
        id: channelMix
        document: root.desk.editor.document
        channel: root.channel
        linked: root.desk.linked
    }
    Connections {
        target: root.desk.backend
        function onChanged() { root.follow(); }
    }
    Connections {
        target: root.desk
        function onWritingStopped() {
            if (root.selected)
                channelMix.rebound();
        }
    }
}
