// SPDX-License-Identifier: AGPL-3.0-or-later
// What one track sends to a return, turned from the return itself.
import QtQuick
import Ghostnote.App

ConsoleSlider {
    id: root
    required property var desk
    /// The track, and the send of it: "reverb" or "delay".
    required property int track
    required property string field
    property real sent: 0
    function follow() {
        sent = desk.backend.channelMix(track)[field] ?? 0;
    }
    objectName: "consoleInput" + track
    tint: desk.hue(track)
    textSize: Theme.fontSmall
    ink: value > 0 ? Theme.ink : Theme.inkSoft
    label: desk.nameOf(track)
    readoutWidth: amount.width
    stored: sent
    document: hand.document
    resettable: true
    Accessible.name: label + " " + amount.text
    Component.onCompleted: follow()
    onTrackChanged: follow()
    onFieldChanged: follow()
    onKept: at => hand.commit(field, at)
    onReset: hand.commit(field, 0)
    ChannelMix {
        id: hand
        document: root.desk.editor.document
        channel: root.track
        onRebound: root.drop()
    }
    Connections {
        target: root.desk.backend
        function onChanged() { root.follow(); }
    }
    PlainLabel {
        id: amount
        anchors.right: parent.right
        anchors.rightMargin: root.inset
        height: root.textHeight
        verticalAlignment: Text.AlignVCenter
        text: qsTr("%1 %").arg(Math.round(root.value * 100))
        font.pixelSize: Theme.fontSmall
        color: root.ink
    }
}
