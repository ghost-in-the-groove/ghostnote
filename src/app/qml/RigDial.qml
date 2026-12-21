// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root
    required property RigEditor editor
    required property int block
    required property var control
    required property string skin
    required property color ink
    required property bool head
    required property bool cabinet

    readonly property real diameter: head ? 54 : cabinet ? 32 : Math.min(width - 1, 39)
    readonly property bool linked: control.macro !== undefined
    readonly property bool locked: linked && control.from === control.to
    readonly property bool turning: drag.pressed && !locked && editor.openId === block
    property real startY
    property real startShare
    property real travel: 0
    readonly property real position: turning ? travel : control.share
    readonly property string reading: turning ? editor.formatValue(control.place, editor.valueAt(control.place, travel)) : control.text
    readonly property string caption: {
        switch (control.key) {
        case "bass":
            return qsTr("Bass");
        case "middle":
            return qsTr("Middle");
        case "treble":
            return qsTr("Treble");
        case "presence":
            return qsTr("Presence");
        case "master":
            return qsTr("Volume");
        case "ratio":
            return qsTr("Ratio");
        case "decay":
            return qsTr("Tail");
        case "time":
            return qsTr("Time");
        case "tone":
            return qsTr("Tone");
        case "drive":
            return qsTr("Gain");
        case "level":
            return qsTr("Level");
        case "threshold":
            return qsTr("Thr.");
        case "attack":
            return qsTr("Atk.");
        case "release":
            return qsTr("Rel.");
        case "feedback":
            return qsTr("Fdbk.");
        case "brightness":
            return qsTr("Tone");
        case "mix":
            return qsTr("Mix");
        default:
            return control.name;
        }
    }

    function select() {
        editor.openId = block;
    }
    function setValue(value: real, preview: bool) {
        if (linked) {
            const position = Math.max(0, Math.min(1, (value - control.from) / (control.to - control.from)));
            if (preview)
                editor.previewRigKnob("macro", control.macro, position);
            else
                editor.commitRigKnob("macro", control.macro, position);
        } else if (preview) {
            editor.preview(control.place, value);
        } else {
            editor.commit(control.place, value);
        }
    }
    function step(amount: real) {
        if (!locked) {
            select();
            setValue(editor.valueAt(control.place, Math.min(1, Math.max(0, control.share + amount))), false);
        }
    }
    function reset() {
        if (!locked) {
            select();
            setValue(control.initial, false);
        }
    }
    function cancel() {
        if (editor && editor.openId === block) {
            if (linked)
                editor.endRigKnob("macro", control.macro);
            else
                editor.endPreview(control.place);
        }
    }

    activeFocusOnTab: true
    Accessible.role: Accessible.Slider
    Accessible.name: control.name + " " + reading
    Accessible.description: linked ? qsTr("Controlled by a rig macro") : qsTr("Drag vertically to adjust. Double-click to reset.")
    Accessible.onIncreaseAction: step(0.01)
    Accessible.onDecreaseAction: step(-0.01)
    Keys.onUpPressed: step(0.01)
    Keys.onRightPressed: step(0.01)
    Keys.onDownPressed: step(-0.01)
    Keys.onLeftPressed: step(-0.01)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Home) {
            reset();
            event.accepted = true;
        }
    }
    ToolTip.visible: drag.containsMouse || turning || activeFocus
    ToolTip.delay: turning ? 0 : Theme.tipDelay
    ToolTip.text: (head ? caption : control.name) + "  " + reading + (linked ? " · " + qsTr("Macro %1").arg(control.linked) : "")

    PlainLabel {
        width: parent.width
        y: root.head ? 1 : dial.y + dial.height - 2
        text: root.caption.toUpperCase()
        font.bold: true
        font.pixelSize: root.head ? 11 : root.width < 40 ? 9 : 10
        minimumPixelSize: 8
        fontSizeMode: Text.HorizontalFit
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        color: root.ink
    }
    Image {
        id: dial
        width: root.diameter
        height: width
        y: root.head ? 18 : 0
        anchors.horizontalCenter: parent.horizontalCenter
        source: "../rig/" + (root.head ? root.skin : "small") + "-dial.png"
        mipmap: true

        Item {
            anchors.fill: parent
            rotation: -136 + root.position * 272
            Rectangle {
                width: parent.width * 0.057
                height: parent.height * (root.head ? 0.207 : 0.30)
                y: parent.height * 0.138
                radius: 1
                anchors.horizontalCenter: parent.horizontalCenter
                color: root.skin === "forge" ? "#ff4a24" : root.skin === "bloom" ? "#152319" : "#fff8d8"
            }
        }
        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: "transparent"
            border.width: 2
            border.color: RigIcons.mint
            visible: root.activeFocus || root.turning
        }
    }
    PlainLabel {
        visible: root.head
        width: root.width
        y: 73
        text: root.reading
        font.bold: true
        font.pixelSize: 12
        horizontalAlignment: Text.AlignHCenter
        color: root.ink
    }

    MouseArea {
        id: drag
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        preventStealing: true
        hoverEnabled: true
        cursorShape: root.locked ? Qt.ForbiddenCursor : Qt.SizeVerCursor
        onPressed: mouse => {
            if (root.locked)
                return;
            root.startY = mapToItem(null, mouse.x, mouse.y).y;
            root.startShare = root.control.share;
            root.travel = root.startShare;
            root.select();
        }
        onPositionChanged: mouse => {
            if (!root.turning)
                return;
            const dy = root.startY - mapToItem(null, mouse.x, mouse.y).y;
            const range = (mouse.modifiers & Qt.ShiftModifier) ? 680 : 160;
            root.travel = Math.max(0, Math.min(1, root.startShare + dy / range));
            root.setValue(root.editor.valueAt(root.control.place, root.travel), true);
        }
        onReleased: {
            if (root.editor.openId === root.block && !root.locked && root.travel !== root.startShare)
                root.setValue(root.editor.valueAt(root.control.place, root.travel), false);
            else if (!root.locked)
                root.cancel();
        }
        onCanceled: root.cancel()
        onDoubleClicked: root.reset()
        onWheel: wheel => root.step(wheel.angleDelta.y > 0 ? 0.01 : -0.01)
    }
    Component.onDestruction: {
        if (drag.pressed)
            cancel();
    }
}
