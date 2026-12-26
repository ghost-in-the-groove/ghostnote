// SPDX-License-Identifier: AGPL-3.0-or-later
// One target for the hovered barline, independent of the number of measures.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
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
    property int amount: 100
    property int initialAmount: 100
    property real initialWidth
    /// The last barline of a line, which the margin holds: its measure takes
    /// room from the others, as much as the pointer goes.
    property bool held: false
    /// Where the pointer puts the barline, in pixels of the page. A line is
    /// justified, so how far a width takes it is only known once laid out: each
    /// layout that comes says, and the next width asked for is nearer (ADR-0504).
    property real goal: 0
    /// Pixels the barline goes for each hundredth, from the last two layouts,
    /// which put it at `seenX` with `seenAmount`.
    property real perCent: 1
    property int seenAmount: 100
    property real seenX: 0
    /// Since the pointer last moved: the widths found too narrow and too wide,
    /// and whether one moved the barline no more.
    property int narrow: 49
    property int wide: 201
    property bool stuck: false
    /// A width was asked for since the last frame, and the pointer moved or a
    /// layout came after it.
    property bool asked: false
    property bool stale: false
    /// The measure before it when it is as wide, on the same line.
    readonly property rect mate: dragging && measure > 0 && box.width > 0
                                 ? view.document.measureBox(pageIndex, measure - 1) : Qt.rect(0, 0, 0, 0)
    readonly property bool even: mate.width > 0 && Math.abs(mate.y - box.y) < 0.01
                                 && Math.abs(mate.width - box.width) * unitSize < perCent
    /// Pixels it holds round its own width and its neighbour's.
    readonly property real magnet: 7

    function goTo(x: real) {
        goal = x;
        narrow = 49;
        wide = 201;
        stuck = false;
        follow();
    }
    /// Once a frame, since no more than one width of each shows.
    function follow() {
        if (asked)
            stale = true;
        else
            aim();
    }
    function ask(wanted: int) {
        amount = Math.max(50, Math.min(200, wanted));
        view.document.previewSpacingAt(measure, amount);
    }
    /// Asks for the width that puts the barline under the pointer, unless it is.
    function aim() {
        asked = true;
        stale = false;
        if (held) {
            const wanted = initialAmount * (1 + (goal - startX * unitSize) / (initialWidth * unitSize));
            ask(Math.abs(wanted - 100) * initialWidth * unitSize / initialAmount < magnet ? 100 : Math.round(wanted));
            return;
        }
        const x = (drawn.x ?? box.x + box.width) * unitSize;
        const shown = view.document.previewShown;
        if (shown !== seenAmount) {
            const slope = (x - seenX) / (shown - seenAmount);
            stuck = slope < 0.05;
            if (!stuck)
                perCent = slope;
            seenAmount = shown;
        }
        seenX = x;
        const off = goal - x;
        if (stuck || Math.abs(off) < (shown === 100 || even ? magnet : perCent / 2 + 0.5))
            return;
        if (off > 0)
            narrow = Math.max(narrow, shown);
        else
            wide = Math.min(wide, shown);
        let next = Math.round(shown + off / perCent);
        if (Math.abs(next - 100) * perCent < magnet)
            next = 100;
        // Between the two there is none: it is as near as it goes.
        if (wide - narrow > 1)
            ask(Math.max(narrow + 1, Math.min(wide - 1, next)));
    }
    /// How it is drawn (ScoreGestures::barlineAt()), and where it stood when
    /// the drag began.
    readonly property var drawn: measure >= 0 && box.width > 0 ? gestures.barlineAt(pageIndex, measure) : ({})
    property real startX: 0
    property real startY: 0
    /// The press went far enough to be a drag, one that Escape may have ended.
    property bool moving: false
    readonly property bool dragging: view.activeDrag === bar
    readonly property bool hasNext: measure + 1 < view.document.measureCount && !view.document.continuous

    function locate(px: real, py: real) {
        if (pressed || options.item?.visible || view.activeDrag)
            return;
        measure = gestures.barlineUnder(pageIndex, px, py, width / 2 / unitSize);
        if (measure >= 0)
            box = view.document.measureBox(pageIndex, measure);
    }

    function cancel() {
        view.endDrag(bar);
    }

    function hideTarget() {
        if (!pressed && !activeFocus && !options.item?.visible)
            measure = -1;
    }

    FrameAnimation {
        running: bar.dragging
        onTriggered: {
            bar.asked = false;
            if (bar.stale)
                bar.aim();
        }
    }
    // The barline goes where each step of the drag lays it out.
    Connections {
        target: bar.view.document
        enabled: bar.measure >= 0
        function onLayoutChanged() {
            const area = bar.view.document.measureBox(bar.pageIndex, bar.measure);
            if (area.width > 0) {
                bar.box = area;
                if (bar.dragging)
                    bar.follow();
            } else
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
    x: (drawn.x ?? box.x + box.width) * unitSize - width / 2
    y: box.y * unitSize
    width: Math.max(8, Math.min(14, unitSize))
    // As far as the grip under a single staff.
    height: Math.max(box.height, (drawn.grip ?? 0) + 0.8 - box.y) * unitSize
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
    }
    onPositionChanged: mouse => {
        if (!(pressedButtons & Qt.LeftButton))
            return;
        const dx = mapToItem(view, mouse.x, mouse.y).x - start.x;
        if (!moving) {
            if (Math.abs(dx) < Qt.styleHints.startDragDistance)
                return;
            moving = true;
            asked = stale = false;
            view.beginDrag(bar);
            initialAmount = view.document.spacingAt(measure);
            initialWidth = box.width;
            const next = view.document.measureBox(pageIndex, measure + 1);
            held = !view.document.continuous && !(next.width > 0 && Math.abs(next.y - box.y) < 0.01);
            amount = initialAmount;
            seenAmount = initialAmount;
            perCent = box.width * unitSize / initialAmount;
            startX = drawn.x ?? box.x + box.width;
            seenX = startX * unitSize;
            startY = box.y;
        }
        if (!dragging)
            return;
        goTo(startX * unitSize + dx);
    }
    onReleased: {
        if (dragging) {
            if (stale)
                aim();
            view.document.commitPreview();
            view.endDrag(bar);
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

    // The barline itself lights up, with a grip in the gap between the staves:
    // what one drags is what is lit (ADR-0491).
    Repeater {
        model: bar.drawn.pieces ?? []

        Rectangle {
            required property point modelData

            objectName: "barlineLit"
            x: (bar.width - width) / 2
            y: (modelData.x - 0.05 - bar.box.y) * bar.unitSize
            width: Math.max(2, 0.28 * bar.unitSize)
            height: (modelData.y - modelData.x + 0.1) * bar.unitSize
            color: Theme.pageAccentInk
        }
    }
    Rectangle {
        id: grip

        objectName: "barlineGrip"
        visible: bar.drawn.grip !== undefined
        anchors.horizontalCenter: parent.horizontalCenter
        y: ((bar.drawn.grip ?? 0) - bar.box.y) * bar.unitSize - height / 2
        width: Math.max(14, 2.3 * bar.unitSize)
        height: width * 1.5 / 2.3
        radius: height / 2
        color: Theme.pageAccent

        Icon {
            anchors.centerIn: parent
            width: grip.width * 0.86
            height: width
            path: Icons.sideways
            color: Theme.pageAccentText
            lineWidth: 2.2
        }
    }
    // Where it was, while it is dragged away from there.
    Shape {
        id: was

        readonly property real tall: (bar.box.height + 1.8) * bar.unitSize

        objectName: "barlineWas"
        // In the line it was in, which may move a hair with its ink.
        visible: bar.dragging && Math.abs(bar.box.y - bar.startY) < 1
        x: bar.startX * bar.unitSize - bar.x
        y: -0.9 * bar.unitSize

        ShapePath {
            strokeColor: Qt.alpha(Theme.pageInk, 0.45)
            strokeWidth: Math.max(1, 0.12 * bar.unitSize)
            strokeStyle: ShapePath.DashLine
            dashPattern: [4, 3]
            fillColor: "transparent"
            PathLine {
                x: 0
                y: was.tall
            }
        }
    }
    Rectangle {
        objectName: "barlineAmount"
        visible: bar.dragging
        anchors.horizontalCenter: parent.horizontalCenter
        y: -2.4 * bar.unitSize - height / 2
        width: amountText.implicitWidth + 12
        height: amountText.implicitHeight + 6
        radius: Theme.radiusSmall
        color: Theme.pageAccent

        Text {
            id: amountText

            anchors.centerIn: parent
            text: bar.even ? qsTr("%1 % · as measure %2").arg(bar.amount).arg(bar.measure) : bar.amount + " %"
            color: Theme.pageAccentText
            font.pixelSize: Math.max(Theme.fontCaption, 1.35 * bar.unitSize)
        }
    }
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
