// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    required property real value
    required property color tint
    property int horizontalAlignment: Text.AlignHCenter
    property color ink: Theme.ink
    property int textSize: Theme.fontCaption
    property bool pan: false
    property bool editing: false
    /// Whether it showed that it had the keyboard as its number was opened.
    property bool ringed: false
    // Halves round away from zero, as PanText writes them.
    readonly property int number: Math.sign(value) * Math.round(Math.abs(value) * 100)
    /// What the field was given: leaving it as it was writes nothing.
    property string given
    signal commit(real amount)
    /// `byKey`: with the Menu key, so that a menu opens beside it and not at the
    /// pointer.
    signal menuRequested(bool byKey)

    function step(delta: real) {
        const next = Math.max(pan ? -100 : 0, Math.min(100, number + delta));
        if (next !== number)
            commit(next / 100);
        if (editing)
            give(next);
    }

    function give(shown: int) {
        input.text = given = String(shown);
        input.selectAll();
    }

    // An undo while the field is open changes what it is over.
    onNumberChanged: {
        if (editing)
            give(number);
    }

    function edit() {
        ringed = visualFocus;
        editing = true;
        give(number);
        input.selectWhole();
    }

    // The keyboard goes back to the number, not with the field it was typed in.
    function leave() {
        const typing = input.activeFocus;
        editing = false;
        if (typing)
            forceActiveFocus(ringed ? Qt.TabFocusReason : Qt.OtherFocusReason);
    }

    Accessible.role: Accessible.Button
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    text: root.pan ? PanText.written(root.value) : qsTr("%1 %").arg(root.number)
    Accessible.name: (root.pan ? qsTr("Pan") : qsTr("Volume")) + " " + text
    ToolTip.visible: hovered && !editing
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: root.pan ? qsTr("Pan: −100 left, 0 centre, 100 right") : qsTr("Volume (%)")
    onClicked: root.edit()
    Keys.onMenuPressed: root.menuRequested(true)
    // Enter that confirmed the number, or was pressed on it, stays here: the
    // fader or the row around it would open its own entry or its track.
    Keys.onReturnPressed: event => event.accepted = true
    Keys.onEnterPressed: event => event.accepted = true
    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.hovered ? Qt.alpha(root.tint, 0.1) : "transparent"
        border.width: root.visualFocus || root.hovered ? 1 : 0
        border.color: root.tint
    }
    contentItem: PlainLabel {
        visible: !root.editing
        text: root.text
        color: root.ink
        horizontalAlignment: root.horizontalAlignment
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: root.textSize
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 9
    }
    Field {
        id: input
        z: 1
        objectName: root.pan ? "editPanValue" : "editVolumeValue"
        visible: root.editing
        anchors.fill: parent
        focusTint: root.tint
        bottomPadding: 3
        Loader {
            active: root.editing
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 2
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - 12
            height: 3
            sourceComponent: LevelPreview {
                centred: root.pan
                field: input
                previous: root.value
                tint: root.tint
            }
        }
        leftPadding: 1
        rightPadding: 1
        horizontalAlignment: TextInput.AlignHCenter
        font.pixelSize: Theme.fontCaption
        Accessible.name: root.pan ? qsTr("Pan") : qsTr("Volume (%)")
        validator: IntValidator { bottom: root.pan ? -100 : 0; top: 100 }
        Keys.onEscapePressed: root.leave()
        Keys.onUpPressed: root.step(1)
        Keys.onDownPressed: root.step(-1)
        onEditingFinished: {
            if (!root.editing)
                return;
            root.leave();
            if (acceptableInput && text !== root.given)
                root.commit(Number.fromLocaleString(Qt.locale(), text) / 100);
        }
        onActiveFocusChanged: {
            if (!activeFocus && !acceptableInput)
                root.editing = false;
        }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested(false)
    }
    WheelHandler {
        target: null
        acceptedModifiers: Qt.NoModifier
        onWheel: event => root.step(Math.sign(event.angleDelta.y))
    }
    WheelHandler {
        target: null
        acceptedModifiers: Qt.ShiftModifier
        onWheel: event => root.step(5 * Math.sign(event.angleDelta.y || event.angleDelta.x))
    }
}
