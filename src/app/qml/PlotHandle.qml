// SPDX-License-Identifier: AGPL-3.0-or-later
// A handle dragged over a plot: a small round one with a letter on it (or a
// pill with its value), lit, pressed and focused alike everywhere, its value
// beside it while it is held or pointed at. It says when it is grabbed, moved,
// let go, given up and nudged by the wheel or the arrows; the view does the rest.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    /// What it is dragged over: the handle stands in its coordinates unless its
    /// view places it itself.
    required property Item area
    /// Its place as shares of the area's width and height.
    property point at
    /// Whether it stays whole inside the area.
    property bool kept: false
    /// Whether, where not kept, no more than half of it passes the top or the
    /// bottom.
    property bool halfPast: false
    property string letter
    /// Wide, with room for its value in place of a letter.
    property bool pill: false
    property string valueText
    /// Whether it is there at all: visible, enabled and in the tab order.
    property bool shown: true
    property bool lit: false
    /// Whether it is filled with its tint.
    property bool filled: held
    property color tint: Theme.accent
    property int cursor: Qt.SizeHorCursor
    property int buttons: Qt.LeftButton
    /// How far past its edges the pointer still takes it.
    property real reach: 4
    readonly property bool held: grip.pressed
    readonly property bool touched: grip.pressed || grip.containsMouse

    property string bubbleText: valueText
    property bool bubbleShown: touched || activeFocus
    /// The value's rectangle, for a view that places it itself.
    readonly property alias bubble: box
    /// Where the value stands from the handle's corner: beside it, above unless
    /// there is no room there.
    property real bubbleX: x + width + box.width + 4 > area.width ? -box.width - 4 : width + 4
    property real bubbleY: y < box.height ? height : -box.height
    /// Whether the value is held inside `bubbleRoom`, in the area's coordinates.
    property bool bubbleKept: false
    property rect bubbleRoom: Qt.rect(0, 0, area.width, area.height)

    /// Pressed, before the drag is measured.
    signal grabbed(int button, int modifiers)
    /// Dragged: where that takes it, as shares of the area, and how far the
    /// pointer went since the press, in pixels. Not with the right button.
    signal moved(real across, real down, real byX, real byY, int modifiers)
    signal released
    signal cancelled
    signal doubleClicked(int button)
    /// Steps of an arrow, or of the wheel (as steps up).
    signal nudged(real across, real up, bool fine, bool wheel)

    function within(value: real, low: real, high: real): real {
        return Math.max(low, Math.min(high, value));
    }

    visible: shown
    enabled: shown
    opacity: enabled ? 1 : 0
    x: {
        const free = at.x * area.width - width / 2;
        return kept ? within(free, 0, area.width - width) : free;
    }
    y: {
        const free = at.y * area.height - height / 2;
        const past = kept ? 0 : height / 2;
        return kept || halfPast ? within(free, -past, area.height - height + past) : free;
    }
    width: pill ? 40 : 16
    height: 16
    radius: 8
    z: 2
    color: lit ? Theme.ink : filled ? tint : Theme.surface
    border.width: activeFocus ? 2 : 1.5
    border.color: activeFocus ? Theme.accentInk : lit ? Theme.ink : tint
    activeFocusOnTab: shown
    Accessible.role: Accessible.Slider

    Text {
        // In a face a plain ring: which it is, its place and its value say.
        visible: !root.kept || root.pill || !isNaN(Number(root.letter))
        anchors.centerIn: parent
        text: root.letter
        textFormat: Text.PlainText
        font.pixelSize: root.pill ? Theme.fontCaption : 9
        font.weight: root.pill ? Font.Normal : Font.DemiBold
        color: root.lit ? Theme.surface
                        : root.filled ? Theme.accentText : root.pill ? Theme.ink : root.tint
        Accessible.ignored: true
    }

    Rectangle {
        id: box

        visible: root.bubbleShown
        x: root.bubbleKept
           ? root.within(root.bubbleX, root.bubbleRoom.x - root.x,
                         root.bubbleRoom.x + root.bubbleRoom.width - root.x - width)
           : root.bubbleX
        y: root.bubbleKept
           ? root.within(root.bubbleY, root.bubbleRoom.y - root.y,
                         root.bubbleRoom.y + root.bubbleRoom.height - root.y - height)
           : root.bubbleY
        width: readout.implicitWidth + 10
        height: readout.implicitHeight + 4
        radius: Theme.radiusSmall
        color: Theme.surface
        border.width: 1
        border.color: Theme.line
        Accessible.ignored: true

        Text {
            id: readout

            anchors.centerIn: parent
            text: root.bubbleText
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.ink
        }
    }

    MouseArea {
        id: grip

        property point from
        property point offset

        anchors.fill: parent
        anchors.margins: -root.reach
        acceptedButtons: root.buttons
        hoverEnabled: true
        preventStealing: true
        cursorShape: root.cursor
        onPressed: mouse => {
            root.forceActiveFocus();
            root.grabbed(mouse.button, mouse.modifiers);
            from = mapToItem(root.area, mouse.x, mouse.y);
            offset = Qt.point(root.at.x * root.area.width - from.x,
                              root.at.y * root.area.height - from.y);
        }
        onPositionChanged: mouse => {
            if (!pressed || pressedButtons & Qt.RightButton)
                return;
            const to = mapToItem(root.area, mouse.x, mouse.y);
            root.moved((to.x + offset.x) / root.area.width, (to.y + offset.y) / root.area.height,
                       to.x - from.x, to.y - from.y, mouse.modifiers);
        }
        onReleased: root.released()
        onCanceled: root.cancelled()
        onDoubleClicked: mouse => root.doubleClicked(mouse.button)
    }

    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            root.nudged(0, event.angleDelta.y / 120,
                        (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0, true);
            event.accepted = true;
        }
    }

    Keys.onPressed: event => {
        const fine = (event.modifiers & Qt.ShiftModifier) !== 0;
        switch (event.key) {
        case Qt.Key_Left:
            root.nudged(-1, 0, fine, false);
            break;
        case Qt.Key_Right:
            root.nudged(1, 0, fine, false);
            break;
        case Qt.Key_Down:
            root.nudged(0, -1, fine, false);
            break;
        case Qt.Key_Up:
            root.nudged(0, 1, fine, false);
            break;
        default:
            return;
        }
        event.accepted = true;
    }
}
