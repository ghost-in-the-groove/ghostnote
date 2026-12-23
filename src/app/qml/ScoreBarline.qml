// SPDX-License-Identifier: AGPL-3.0-or-later
// One target for the hovered barline, independent of the number of measures.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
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
    property real initialWidth
    property int direction: 0
    property int amount: 100
    /// The press went far enough to be a drag, one that Escape may have ended.
    property bool moving: false
    readonly property bool dragging: view.activeDrag === bar
    readonly property bool hasNext: measure + 1 < view.document.measureCount && !view.document.continuous

    function locate(px: real, py: real) {
        if (pressed || options.item?.visible || view.activeDrag)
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

    function cancel() {
        view.dragSong?.cancelPreview();
        view.endDrag(bar);
    }

    function hideTarget() {
        if (!pressed && !activeFocus && !options.item?.visible)
            measure = -1;
    }

    // The barline goes where each step of the drag lays it out.
    Connections {
        target: bar.view.document
        enabled: bar.measure >= 0
        function onLayoutChanged() {
            const area = bar.view.document.measureBox(bar.pageIndex, bar.measure);
            if (area.width > 0)
                bar.box = area;
            else
                bar.hideTarget();
        }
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
            view.beginDrag(bar);
            initialSpacing = view.document.spacingAt(measure);
            initialWidth = box.width;
        }
        if (!dragging)
            return;
        direction = hasNext && Math.abs(dy) > Math.abs(dx) && Math.abs(dy) > 16
                    ? Math.sign(dy) : 0;
        if (direction) {
            view.document.cancelPreview();
        } else {
            amount = Math.max(50, Math.min(200, Math.round(initialSpacing * (1 + dx / (initialWidth * unitSize)))));
            view.document.previewSpacingAt(measure, amount);
        }
    }
    onReleased: {
        if (dragging) {
            view.endDrag(bar);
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
        if (dragging)
            cancel();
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
        readonly property rect nextBox: bar.direction && bar.dragging
            ? bar.view.document.measureBox(bar.pageIndex, bar.measure + 1) : Qt.rect(0, 0, 0, 0)
        visible: nextBox.width > 0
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
    ToolTip.visible: dragging
    ToolTip.text: direction > 0 ? qsTr("Start the next system here")
                  : direction < 0 ? qsTr("Keep together if space allows") : amount + "%"

    Loader {
        id: options
        active: false
        sourceComponent: AppMenu {
            id: barMenu

            property alias spacingControl: widthBox
            readonly property int first: bar.view.document.hasSelection
                                         ? bar.view.document.selectionFirst + 1 : 1
            readonly property int last: bar.view.document.hasSelection
                                        ? bar.view.document.selectionLast + 1 : bar.view.document.measureCount
            readonly property string span: qsTr("Measures %1–%2").arg(first).arg(last)
            readonly property bool grouping: (keep.highlighted && keep.enabled)
                                             || (loop.highlighted && loop.enabled)
                                             || restore.highlighted || groups.visible
            readonly property bool breaking: bar.hasNext && (systemBreak.highlighted || pageChoice.highlighted)
            readonly property bool widthEdit: panelHover.hovered || currentIndex <= 0
            readonly property int currentWidth: visible && bar.measure >= 0
                                                ? bar.view.document.spacingAt(bar.measure) : 100

            onClosed: Qt.callLater(bar.hideTarget)
            Item {
                implicitWidth: Theme.scaled(310)
                implicitHeight: panel.implicitHeight + 12
                HoverHandler { id: panelHover }

                ColumnLayout {
                    id: panel

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 6

                    MeasureStrip {
                        objectName: "barlinePreview"
                        Layout.fillWidth: true
                        readonly property bool span: barMenu.grouping && !barMenu.widthEdit
                        mark: span ? barMenu.first : bar.measure + 1
                        marked: span ? barMenu.last - barMenu.first + 1
                                : removeBreak.highlighted && bar.hasNext && !barMenu.widthEdit ? 2 : 1
                        first: span ? barMenu.first : Math.max(1, mark - 1)
                        count: (span ? barMenu.last : bar.view.document.measureCount) - first + 1
                        perSystem: groups.visible ? Math.max(0, groups.currentIndex + 1) : 0
                        splitAfter: barMenu.breaking && !barMenu.widthEdit ? mark : 0
                        widthPercent: barMenu.widthEdit ? widthBox.value
                                      : span ? 100 : barMenu.currentWidth
                        pageBreak: pageChoice.highlighted && splitAfter > 0
                    }
                    RowLayout {
                        PlainLabel {
                            Layout.fillWidth: true
                            color: Theme.ink
                            font.weight: Font.DemiBold
                            text: qsTr("Measure %1").arg(bar.measure + 1)
                            elide: Text.ElideRight
                        }
                        Stepper {
                            id: widthBox

                            objectName: "barlineSpacing"
                            Layout.preferredWidth: Theme.scaled(108)
                            from: 50
                            to: 200
                            editable: true
                            live: true
                            Accessible.name: qsTr("Measure width (%)")
                            Keys.onReturnPressed: applyWidth.click()
                            Keys.onEnterPressed: applyWidth.click()
                        }
                        Label {
                            text: "%"
                            color: Theme.inkSoft
                        }
                        TextButton {
                            id: applyWidth
                            text: qsTr("Apply")
                            kind: "main"
                            Accessible.name: qsTr("Apply width (%1%)").arg(widthBox.value)
                            onClicked: {
                                bar.view.document.setSpacingAt(bar.measure, widthBox.value);
                                barMenu.close();
                            }
                        }
                    }
                }
            }
            AppMenuSeparator {}
            AppMenuItem {
                id: systemBreak
                iconPath: Icons.systemBreak
                text: qsTr("Start a new system here")
                enabled: bar.hasNext
                onTriggered: bar.gestures.changeBreak(bar.measure + 1, ScoreDocument.System)
            }
            AppMenuItem {
                id: pageChoice
                iconPath: Icons.pageBreak
                text: qsTr("Start a new page here")
                enabled: bar.hasNext
                onTriggered: bar.gestures.changeBreak(bar.measure + 1, ScoreDocument.Page)
            }
            AppMenuItem {
                id: removeBreak
                iconPath: Icons.close
                text: qsTr("Remove break")
                enabled: bar.hasNext
                onTriggered: bar.gestures.changeBreak(bar.measure + 1, ScoreDocument.Auto)
            }
            AppMenuSeparator {}
            AppMenuItem {
                id: keep
                iconPath: Icons.keepWith
                text: qsTr("Keep selected measures together")
                enabled: bar.view.document.selectionLast > bar.view.document.selectionFirst
                onTriggered: bar.gestures.groupMeasures(0)
            }
            AppMenu {
                id: groups
                title: qsTr("Measures per system")
                previewTitle: barMenu.span
                previewIcon: Icons.systemBreak
                enabled: !bar.view.document.continuous
                Repeater {
                    model: 4
                    delegate: AppMenuItem {
                        id: groupSize
                        required property int index
                        text: String(index + 1)
                        previewTitle: qsTr("%1 per system").arg(index + 1)
                        previewDetail: barMenu.span
                        onTriggered: bar.gestures.groupMeasures(index + 1)
                        Row {
                            anchors.right: parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 3
                            Repeater {
                                model: groupSize.index + 1
                                Rectangle {
                                    width: 84 / (groupSize.index + 1) - 3
                                    height: 12
                                    radius: 2
                                    color: groupSize.highlighted ? Theme.accentWash : Theme.hover
                                    border.color: groupSize.highlighted ? Theme.accent : Theme.faint
                                }
                            }
                        }
                    }
                }
            }
            AppMenuItem {
                id: restore
                iconPath: Icons.undo
                text: qsTr("Restore automatic breaks")
                onTriggered: bar.view.document.unlockBreaks()
            }
            AppMenuSeparator {}
            AppMenuItem {
                id: loop
                iconPath: Icons.loop
                text: qsTr("Loop selected measures")
                enabled: bar.view.document.hasSelection && !!bar.view.chordAudio
                onTriggered: bar.view.loopMeasures(bar.view.document.selectionFirst, bar.view.document.selectionLast)
            }
        }
    }
}
