// SPDX-License-Identifier: AGPL-3.0-or-later
// What comes into a return, at a glance: a bar per track, in its colour and as
// high as what it sends. A click opens the sends themselves (ConsoleInputs).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

ConsoleButton {
    id: root
    required property var strip
    readonly property var desk: strip.desk
    property bool roomy: strip.plan.roomy
    property var sends: []
    function update() {
        sends = desk.backend.sendsTo(strip.channel);
    }

    objectName: "consoleInputs" + strip.channel
    small: true
    rounding: 3
    hint: {
        const heard = root.sends.map((v, i) => [root.desk.nameOf(i), v]).filter(e => e[1] > 0)
                                .map(e => qsTr("%1 %2 %").arg(e[0]).arg(Math.round(e[1] * 100)));
        return qsTr("Into %1: %2").arg(root.strip.name).arg(heard.join(", ") || qsTr("nothing"));
    }
    Component.onCompleted: update()
    onClicked: root.desk.showInputs(root.strip.channel, root)
    onVisibleChanged: {
        if (visible)
            update();
    }
    Connections {
        target: root.desk.backend
        enabled: root.visible
        function onChanged() { root.update(); }
    }
    contentItem: Item {
        Grid {
            anchors.centerIn: parent
            columns: root.roomy ? 1 : 2
            spacing: root.roomy ? 3 : 5
            horizontalItemAlignment: Grid.AlignHCenter
            verticalItemAlignment: Grid.AlignVCenter
            LayoutMirroring.enabled: !root.roomy
            Row {
                id: bars
                readonly property int room: root.roomy ? Math.min(Theme.scaled(88), root.width - 4)
                                                       : Math.min(Theme.scaled(120), root.width - (word.visible ? word.width + 18 : 6))
                readonly property int gap: root.sends.length > 10 ? 1 : 2
                height: Theme.scaled(root.roomy ? 24 : root.strip.tiny ? 13 : 18)
                spacing: gap
                Repeater {
                    model: root.sends.length
                    Rectangle {
                        required property int index
                        readonly property real sent: root.sends[index] ?? 0
                        width: Math.max(1, (bars.room - bars.gap * (root.sends.length - 1)) / root.sends.length)
                        height: bars.height
                        radius: Math.min(2, width / 2)
                        color: Theme.hover
                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            // A line of its colour even with nothing sent: whose it is.
                            height: Math.max(2, parent.height * parent.sent)
                            radius: Math.min(parent.radius, height / 2)
                            color: root.desk.hue(parent.index)
                        }
                    }
                }
            }
            Row {
                id: word
                visible: root.roomy || !root.strip.plan.narrow
                spacing: 4
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 15
                    height: 15
                    path: Icons.route
                    color: Theme.inkSoft
                }
                PlainLabel {
                    tells: false
                    text: qsTr("Inputs")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.ink
                }
            }
        }
    }
}
