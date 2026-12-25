// SPDX-License-Identifier: AGPL-3.0-or-later
// What a track sends to a return, in its column of the console: the name, the
// amount, and a rail under both.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

ConsoleSlider {
    id: root
    required property var strip
    required property string modelData
    /// Two of them share a row, so the name is its first letter.
    property bool brief: false
    /// Its number alone, without the per cent sign.
    property bool numeral: strip.plan.narrow
    readonly property string title: modelData === "reverb" ? qsTr("Reverb") : qsTr("Delay")
    readonly property color text: value > 0 || hovered || pressed ? Theme.ink : Theme.gauge

    objectName: "consoleSend" + strip.channel + "_" + modelData
    tint: strip.hue
    ink: text
    textSize: Theme.fontSmall
    railHeight: filled ? height : strip.tiny ? 3 : 4
    inset: brief ? 2 : 3
    label: brief ? title.charAt(0) : title
    readoutWidth: amount.width
    focusPolicy: filled ? Qt.StrongFocus : Qt.TabFocus
    stored: strip.mix[modelData] ?? 0
    document: strip.hand.document
    Accessible.name: strip.name + " · " + title
    ToolTip.visible: hovered && !amount.hovered && !pressed
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: qsTr("Send to %1").arg(title)
    onHeard: at => strip.desk.writeControl(strip.channel, modelData, at, false)
    onKept: at => strip.change(modelData, at)
    onDropped: strip.desk.dropControl()
    onMenuRequested: strip.desk.automate(strip.channel, modelData + "-send")
    Connections {
        target: root.strip.hand
        function onRebound() {
            root.drop();
            amount.editing = false;
        }
    }
    MixValue {
        id: amount
        anchors.right: parent.right
        // Its digits' alone: what is left is its name's.
        width: root.numeral && !root.brief && !editing ? Theme.scaled(2 + 7 * text.length) + rightPadding : Math.max(Theme.scaled(26), root.width * (root.brief ? 0.62 : 0.4))
        height: root.textHeight
        padding: 0
        rightPadding: root.filled ? 8 : 3
        horizontalAlignment: Text.AlignRight
        tint: root.tint
        ink: root.text
        textSize: Theme.fontSmall
        text: root.numeral ? String(number) : qsTr("%1 %").arg(number)
        value: root.value
        Accessible.name: root.Accessible.name + " " + text
        ToolTip.text: qsTr("Send (%)")
        onCommit: v => root.strip.change(root.modelData, v)
        onMenuRequested: root.menuRequested()
    }
}
