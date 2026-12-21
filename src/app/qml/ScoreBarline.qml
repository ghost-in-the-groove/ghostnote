// SPDX-License-Identifier: AGPL-3.0-or-later
// One target for the hovered barline, independent of the number of measures.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MouseArea {
    id: bar

    required property var view
    required property ScoreGestures gestures
    required property int pageIndex
    readonly property real unitSize: view.unit * view.shownZoom
    property int measure: -1
    property rect box
    property point start
    property int initialSpacing
    property int direction: 0
    property int amount: 100
    property bool moving: false
    readonly property bool hasNext: measure + 1 < view.document.measureCount && !view.document.continuous

    function locate(px: real, py: real) {
        if (pressed || options.item?.visible || view.gripDragging)
            return;
        const at = gestures.measureUnder(pageIndex, px - 0.5 * width / unitSize, py);
        const area = view.document.measureBox(pageIndex, at);
        if (at < 0 || !area.width || Math.abs(px - area.x - area.width) * unitSize > width / 2
                || py < area.y || py > area.y + area.height) {
            measure = -1;
            return;
        }
        measure = at;
        box = area;
    }

    function hideTarget() {
        if (!pressed && !activeFocus && !options.item?.visible)
            measure = -1;
    }

    visible: measure >= 0
    activeFocusOnTab: visible
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Width of measure %1").arg(measure + 1)
    function step(delta: int) {
        view.document.setSpacingAt(measure, view.document.spacingAt(measure) + delta);
    }
    Keys.onLeftPressed: step(-10)
    Keys.onRightPressed: step(10)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Home) {
            view.document.setSpacingAt(measure, 100);
            event.accepted = true;
        }
    }
    Keys.onEscapePressed: view.forceActiveFocus()
    x: (box.x + box.width) * unitSize - width / 2
    y: box.y * unitSize
    width: Math.max(8, Math.min(14, unitSize))
    height: box.height * unitSize
    z: 5
    cursorShape: Qt.SizeHorCursor
    acceptedButtons: Qt.LeftButton | Qt.RightButton
    preventStealing: true
    onPressed: mouse => {
        view.forceActiveFocus();
        if (mouse.button === Qt.RightButton) {
            options.active = true;
            options.item.spacingControl.value = view.document.spacingAt(measure);
            options.item.popup();
            return;
        }
        start = mapToItem(view, mouse.x, mouse.y);
        moving = false;
        direction = 0;
    }
    onPositionChanged: mouse => {
        if (!(pressedButtons & Qt.LeftButton))
            return;
        const at = mapToItem(view, mouse.x, mouse.y);
        const dx = at.x - start.x;
        const dy = at.y - start.y;
        if (!moving) {
            if (Math.max(Math.abs(dx), Math.abs(dy)) < Qt.styleHints.startDragDistance)
                return;
            moving = true;
            view.gripDragging = true;
            initialSpacing = view.document.spacingAt(measure);
        }
        if (!view.gripDragging)
            return;
        direction = hasNext && Math.abs(dy) > Math.abs(dx) && Math.abs(dy) > 16
                    ? Math.sign(dy) : 0;
        if (direction) {
            view.document.cancelPreview();
        } else {
            amount = Math.max(50, Math.min(200, Math.round(initialSpacing * (1 + dx / (box.width * unitSize)))));
            view.document.previewSpacingAt(measure, amount);
        }
    }
    onReleased: {
        if (moving && view.gripDragging) {
            view.gripDragging = false;
            if (direction)
                gestures.changeBreak(measure + 1, direction > 0 ? ScoreDocument.System : ScoreDocument.Keep);
            else
                view.document.commitPreview();
        }
        moving = false;
        if (!containsMouse)
            hideTarget();
    }
    onCanceled: {
        if (moving)
            view.cancelGrip();
        moving = false;
    }
    onDoubleClicked: mouse => {
        if (mouse.button === Qt.LeftButton) {
            view.document.setSpacingAt(measure, 100);
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: 3
        height: parent.height
        color: Theme.pageAccent
    }
    // Mark the music that would cross the system boundary before release.
    Rectangle {
        readonly property rect nextBox: bar.direction && bar.moving
            ? bar.view.document.measureBox(bar.pageIndex, bar.measure + 1) : Qt.rect(0, 0, 0, 0)
        visible: bar.view.gripDragging && nextBox.width > 0
        x: nextBox.x * bar.unitSize - bar.x
        y: nextBox.y * bar.unitSize - bar.y + bar.direction * bar.unitSize
        width: nextBox.width * bar.unitSize
        height: nextBox.height * bar.unitSize
        radius: 4
        color: Qt.alpha(Theme.pageAccent, 0.13)
        border.color: Theme.pageAccent
        Text {
            anchors.centerIn: parent
            text: bar.direction > 0 ? "↓" : "↑"
            color: Theme.pageAccentInk
            font.pixelSize: 24
        }
    }
    ToolTip.visible: moving && view.gripDragging
    ToolTip.text: direction > 0 ? qsTr("Start the next system here")
                  : direction < 0 ? qsTr("Keep together if space allows") : amount + "%"

    Loader {
        id: options
        active: false
        sourceComponent: Menu {
            property alias spacingControl: widthBox
            onClosed: Qt.callLater(bar.hideTarget)
            Stepper {
                id: widthBox
                from: 50
                to: 200
                editable: true
                Accessible.name: qsTr("Measure width (%)")
            }
            MenuItem {
                text: qsTr("Apply width (%1%)").arg(widthBox.value)
                onTriggered: bar.view.document.setSpacingAt(bar.measure, widthBox.value)
            }
            MenuItem {
                text: qsTr("Start a new system here")
                enabled: bar.hasNext
                onTriggered: bar.gestures.changeBreak(bar.measure + 1, ScoreDocument.System)
            }
            MenuItem {
                text: qsTr("Start a new page here")
                enabled: bar.hasNext
                onTriggered: bar.gestures.changeBreak(bar.measure + 1, ScoreDocument.Page)
            }
            MenuItem {
                text: qsTr("Remove break")
                enabled: bar.hasNext
                onTriggered: bar.gestures.changeBreak(bar.measure + 1, ScoreDocument.Auto)
            }
            MenuItem {
                text: qsTr("Keep selected measures together")
                enabled: bar.view.document.selectionLast > bar.view.document.selectionFirst
                onTriggered: bar.gestures.groupMeasures(0)
            }
            Menu {
                title: qsTr("Measures per system")
                enabled: !bar.view.document.continuous
                Repeater {
                    model: 4
                    delegate: MenuItem {
                        required property int index
                        text: String(index + 1)
                        onTriggered: bar.gestures.groupMeasures(index + 1)
                    }
                }
            }
            MenuItem {
                text: qsTr("Restore automatic breaks")
                onTriggered: bar.view.document.unlockBreaks()
            }
            MenuItem {
                text: qsTr("Loop selected measures")
                enabled: bar.view.document.hasSelection && !!bar.view.chordAudio
                onTriggered: bar.view.loopMeasures(bar.view.document.selectionFirst, bar.view.document.selectionLast)
            }
        }
    }
}
