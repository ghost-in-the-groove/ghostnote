// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import Ghostnote.App

// Both presentations commit through the same parameter / macro mapping.
Item {
    id: root
    required property RigEditor editor
    required property int block
    required property var control
    required property bool slider
    required property color accent

    RigDial {
        id: dial
        anchors.centerIn: parent
        scale: Math.max(0.7, Math.min(1.45, (root.height - 26) / 54))
        width: root.width / scale
        height: 54
        anchors.verticalCenterOffset: -8
        visible: !root.slider
        editor: root.editor
        block: root.block
        control: root.control
        head: false
        cabinet: false
        skin: "small"
        ink: RigIcons.silver
    }
    PlainLabel {
        visible: root.slider
        anchors.top: parent.top
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        color: RigIcons.silver
        font.pixelSize: Theme.fontSmall
        text: dial.caption
    }
    Slider {
        id: fader
        visible: root.slider
        enabled: !dial.locked
        width: parent.width
        anchors.verticalCenter: parent.verticalCenter
        value: root.control.share
        focusPolicy: Qt.StrongFocus
        leftPadding: 7
        rightPadding: 7
        Accessible.name: dial.caption
        property bool edited: false
        function apply(preview: bool) {
            dial.select();
            dial.setValue(root.editor.valueAt(root.control.place, value), preview);
            edited = preview;
        }
        onMoved: apply(pressed)
        onPressedChanged: if (!pressed && edited)
            apply(false)
        Component.onDestruction: if (edited)
            dial.cancel()
        background: Rectangle {
            anchors.centerIn: parent
            width: parent.width - 12
            height: 4
            radius: 2
            color: RigIcons.edge
            Rectangle {
                height: parent.height
                width: parent.width * fader.visualPosition
                color: root.accent
                radius: 2
            }
        }
        handle: Rectangle {
            width: 14
            height: 14
            radius: 7
            x: (parent.width - width) * fader.visualPosition
            anchors.verticalCenter: parent.verticalCenter
            color: fader.visualFocus || fader.pressed ? RigIcons.mint : "#edf3f6"
        }
    }
    PlainLabel {
        anchors.bottom: parent.bottom
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        text: root.slider && fader.pressed ? root.editor.formatValue(root.control.place, root.editor.valueAt(root.control.place, fader.value)) : dial.reading
        color: root.accent
        font.pixelSize: 14
        font.bold: true
        elide: Text.ElideRight
    }
}
