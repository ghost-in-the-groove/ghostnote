// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's pan as a bar, from its centre to where the sound is.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

ConsoleSlider {
    id: root
    required property var strip
    readonly property var desk: strip.desk

    objectName: "consolePan" + strip.channel
    filled: true
    from: -1
    to: 1
    stepSize: 0.01
    origin: 0.5
    label: ""
    tint: strip.hue
    textSize: Theme.fontSmall
    ink: Theme.inkSoft
    inset: 8
    readoutWidth: amount.width
    stored: strip.mix.pan ?? 0
    document: strip.hand.document
    resettable: true
    Accessible.name: strip.name + " · " + qsTr("Pan")
    onHeard: at => {
        strip.hand.preview("pan", at);
        desk.writeControl(strip.channel, "pan", at, false);
    }
    onKept: at => strip.change("pan", at)
    onDropped: {
        strip.hand.cancel();
        desk.dropControl();
    }
    onReset: strip.change("pan", 0)
    onMenuRequested: desk.automate(strip.channel, "pan")
    ToolTip.visible: hovered && !pressed && !amount.hovered
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: qsTr("Double-click to centre · Right-click for automation")
    Connections {
        target: root.strip.hand
        function onRebound() {
            root.drop();
            amount.editing = false;
        }
    }
    MixValue {
        id: amount
        x: root.label.length > 0 ? parent.width - width : (parent.width - width) / 2
        width: Math.min(Theme.scaled(44), root.width)
        height: root.height
        padding: 0
        rightPadding: root.label.length > 0 ? 8 : 0
        horizontalAlignment: root.label.length > 0 ? Text.AlignRight : Text.AlignHCenter
        pan: true
        tint: root.tint
        ink: root.value === 0 ? Theme.inkSoft : Theme.ink
        textSize: Theme.fontSmall
        value: root.value
        onCommit: v => root.strip.change("pan", v)
        onMenuRequested: root.menuRequested()
    }
}
