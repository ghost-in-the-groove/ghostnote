// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root
    required property TunerController tuner
    required property AudioController playback

    implicitHeight: Theme.scaled(34)

    // Keep the requested frequency while the output opens and A4 or the
    // selected string may change. Ordinary song playback never starts this.
    property real requestedHz: 0
    readonly property real toneHz: requestedHz > 0 && playback && playback.playing ? requestedHz : 0
    Connections {
        target: root.playback
        function onPlayingChanged() {
            if (!root.playback.playing) root.requestedHz = 0;
            else if (root.requestedHz > 0) toneEnd.restart();
        }
    }
    Timer {
        id: toneEnd
        interval: 1500
        onTriggered: root.requestedHz = 0
    }
    onVisibleChanged: if (!visible) requestedHz = 0

    component Chip: AbstractButton {
        id: chip
        height: root.height
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.name: text
        ToolTip.text: text
        ToolTip.visible: hovered && !adjust.visible
        ToolTip.delay: Theme.tipDelay
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            color: chip.down || chip.checked ? Theme.accentWash : chip.hovered ? Theme.hover : Theme.surface
            border.color: chip.visualFocus || chip.checked ? Theme.accentInk : Theme.line
            radius: Theme.radiusSheet
        }
    }

    Chip {
        objectName: "tunerListen"
        width: height
        text: qsTr("Play reference tone (%1 Hz)").arg(Number(root.tuner.targetHz).toLocaleString(Qt.locale(), "f", 1))
        enabled: !!root.playback
        checked: root.toneHz > 0
        contentItem: Icon {
            path: Icons.referenceNote
            color: Theme.accentInk
        }
        padding: Theme.scaled(6)
        onClicked: {
            root.requestedHz = root.tuner.targetHz;
            root.playback.playTestTone(root.requestedHz, toneEnd.interval / 1000);
            toneEnd.restart();
        }
    }

    Chip {
        id: reference
        objectName: "tunerReference"
        anchors.right: parent.right
        width: value.implicitWidth + Theme.scaled(34)
        text: qsTr("Reference A4 · Scroll to adjust")
        checked: adjust.visible
        onClicked: adjust.open()
        Keys.onUpPressed: ++root.tuner.a4
        Keys.onDownPressed: --root.tuner.a4
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            x: 5
            width: Theme.scaled(17)
            height: width
            path: Icons.tuner
            color: Theme.accentInk
        }
        Text {
            id: value
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 8
            text: qsTr("%1 Hz").arg(root.tuner.a4)
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            property real delta: 0
            onWheel: wheel => {
                delta += wheel.angleDelta.y / 120;
                const steps = Math.trunc(delta);
                delta -= steps;
                root.tuner.a4 += steps;
                wheel.accepted = true;
            }
        }
        Popup {
            id: adjust
            x: reference.width - width
            y: reference.height + 5
            margins: 6
            padding: 10
            focus: true
            background: Rectangle {
                color: Theme.surface
                border.color: Theme.gauge
                radius: Theme.radiusSheet
            }
            contentItem: Column {
                spacing: 6
                Text {
                    text: qsTr("Reference A4")
                    color: Theme.ink
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                }
                Stepper {
                    objectName: "tunerA4Stepper"
                    width: Theme.scaled(150)
                    Accessible.name: qsTr("Reference A4")
                    from: 400
                    to: 480
                    value: root.tuner.a4
                    textFromValue: (value, locale) => qsTr("%1 Hz").arg(value)
                    valueFromText: (text, locale) => parseInt(text.replace(/[^0-9]/g, ""))
                    onValueModified: root.tuner.a4 = value
                }
                TextButton {
                    width: parent.width
                    text: qsTr("Reset to 440 Hz")
                    onClicked: root.tuner.a4 = 440
                }
            }
        }
    }
}
