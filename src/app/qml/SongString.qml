// SPDX-License-Identifier: AGPL-3.0-or-later
// A seekable overview of the played song, including section names and A-B loop handles.
import QtCore as Core
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    property ScoreDocument document: null
    property bool remember: false
    property int mode: 0
    property bool compact: true
    property bool labels: true
    property bool numbers: false
    property bool highlight: true

    Loader {
        id: store

        active: root.remember
        sourceComponent: Core.Settings {
            category: "SongTimeline"
            property int mode: 0
            property bool compact: true
            property bool labels: true
            property bool numbers: false
            property bool highlight: true
        }
        onLoaded: {
            root.mode = Math.max(0, Math.min(3, item.mode));
            root.compact = item.compact;
            root.labels = item.labels;
            root.numbers = item.numbers;
            root.highlight = item.highlight;
        }
    }

    readonly property var options: optionsLoader.item
    readonly property int displayMode: options?.tryDefaults ? 0
                                      : options?.candidateMode >= 0 ? options.candidateMode : mode
    readonly property bool displayCompact: options?.tryDefaults || (options?.tryCompact ? !compact : compact)
    readonly property bool displayHighlight: options?.tryDefaults || (options?.tryHighlight ? !highlight : highlight)
    readonly property int labelStyle: !labels ? 0 : numbers ? 2 : 1
    readonly property int displayLabels: options?.tryDefaults ? 1
                                        : options?.candidateLabels >= 0 ? options.candidateLabels : labelStyle

    function showOptions(atX: real, atY: real) {
        optionsLoader.active = true;
        const anchor = mapToItem(Overlay.overlay, atX, Math.max(64, height, atY));
        const panel = optionsLoader.item;
        panel.x = Math.min(anchor.x, Overlay.overlay.width - panel.width - 6);
        // Keep the popup still even when the preview changes the track height.
        panel.y = anchor.y + 6;
        panel.open();
    }

    Loader {
        id: optionsLoader

        active: false
        sourceComponent: TimelineOptions {
            mode: root.mode
            compact: root.compact
            highlight: root.highlight
            labelStyle: root.labelStyle
            onChooseMode: next => root.mode = next
            onChooseLabels: next => {
                root.labels = next > 0;
                root.numbers = next === 2;
            }
            onToggleCompact: root.compact = !root.compact
            onToggleHighlight: root.highlight = !root.highlight
            onRestore: {
                root.mode = 0;
                root.labels = root.compact = root.highlight = true;
                root.numbers = false;
            }
            onClosed: {
                if (store.item) {
                    store.item.mode = root.mode;
                    store.item.compact = root.compact;
                    store.item.numbers = root.numbers;
                    store.item.labels = root.labels;
                    store.item.highlight = root.highlight;
                }
                optionsLoader.active = false;
            }
        }
    }

    /// Where playback stands and how long the song lasts, in seconds.
    property real position: 0
    property real duration: 0
    /// The A-B loop: A marked, or A to B looping.
    property bool loopMarked: false
    property bool looping: false
    property real loopFrom: 0
    property real loopTo: 0
    /// Where each section starts: a list of { name, seconds }.
    property var sections: []
    /// What rides the string at the position: the number of the measure there.
    property string marker
    /// Where the caret's measure starts, in seconds: a taller tick; negative
    /// for none.
    property real caretSeconds: -1
    /// Where the measures played start, in seconds.
    property var measureStarts: []
    /// A tick every so many measures, so that they stand apart.
    readonly property int tickStep: {
        const room = Math.max(1, Math.floor(width / 12));
        let step = 1;
        while (measureStarts.length / step > room)
            step *= 2;
        return step;
    }
    readonly property var ticks: measureStarts.filter((start, index) => index > 0
                                                                        && index % tickStep === 0)
    readonly property int tickCount: ticks.length
    /// Whether playback has left the start: the string is lit up to it then.
    readonly property bool moved: position > 0

    signal seekRequested(real seconds)
    signal loopRangePreview(int firstMeasure, int lastMeasure)
    signal loopMeasuresAdjusted(int firstMeasure, int lastMeasure)

    readonly property int measureCount: measureStarts.length
    readonly property bool loopHandlesVisible: root.enabled && root.looping && root.measureCount > 0
    property string draggingHandle: ""
    property int previewFirstMeasure: -1
    property int previewLastMeasure: -1
    property int dragBaseFirstMeasure: -1
    property int dragBaseLastMeasure: -1
    property int savedPreviewFirstMeasure: -1
    property int savedPreviewLastMeasure: -1
    readonly property int baseFirstMeasure: {
        if (!looping || measureCount === 0)
            return -1;
        return measureAtSeconds(loopFrom);
    }
    readonly property int baseLastMeasure: {
        if (!looping || measureCount === 0)
            return -1;
        let at = baseFirstMeasure;
        for (let index = Math.max(0, baseFirstMeasure); index < measureStarts.length; ++index) {
            if (Number(measureStarts[index]) < loopTo - 1e-3)
                at = index;
            else
                break;
        }
        return at;
    }
    readonly property bool hasPreviewMeasures: previewFirstMeasure >= 0
                                               && previewLastMeasure >= previewFirstMeasure
                                               && previewLastMeasure < measureCount
    readonly property int activeFirstMeasure: hasPreviewMeasures
                                              ? previewFirstMeasure : baseFirstMeasure
    readonly property int activeLastMeasure: hasPreviewMeasures
                                             ? previewLastMeasure : baseLastMeasure
    readonly property real shownLoopFrom: hasPreviewMeasures
                                          ? measureStartAt(previewFirstMeasure) : loopFrom
    readonly property real shownLoopTo: hasPreviewMeasures
                                        ? measureEndAt(previewLastMeasure) : loopTo
    readonly property real loopStartX: xAt(shownLoopFrom)
    readonly property real loopEndX: Math.max(loopStartX, xAt(shownLoopTo))
    readonly property real loopMidX: (loopStartX + loopEndX) / 2

    readonly property real span: Math.max(0.001, duration)
    /// Up to where the start of the song keeps clear on the left: the mark of
    /// the command bar sits above it, and the marker at measure 1 would touch it.
    property real startClear: 0
    /// Room at both ends, so that the marker never leaves the window; at the
    /// start also what keeps the marker (half of it is 13) off `startClear`.
    readonly property real inset: 16
    readonly property real insetStart: Math.max(inset, startClear + 13)
    readonly property real reach: Math.max(1, width - insetStart - inset)
    /// The middle of the string, from the top of this item.
    readonly property real lineY: (height + sectionHeight) / 2

    function xAt(seconds: real): real {
        return insetStart + reach * Math.max(0, Math.min(1, seconds / span));
    }
    function secondsAt(x: real): real {
        return span * Math.max(0, Math.min(1, (x - insetStart) / reach));
    }
    /// Where a measure's step from the position lands: the next measure's
    /// start, or back to the start of the measure playing, and from there of
    /// the one before.
    function stepFrom(seconds: real, forward: bool): real {
        let at = 0;
        for (let index = 0; index < measureStarts.length; ++index) {
            if (measureStarts[index] <= seconds + 1e-3)
                at = index;
        }
        const start = measureStarts.length > 0 ? measureStarts[at] : 0;
        if (forward)
            return at + 1 < measureStarts.length ? measureStarts[at + 1] : duration;
        return seconds > start + 0.05 ? start : at > 0 ? measureStarts[at - 1] : 0;
    }
    /// "m:ss" for a number of seconds.
    function clock(seconds: real): string {
        const whole = Math.max(0, Math.floor(seconds));
        const rest = whole % 60;
        return Math.floor(whole / 60) + ":" + (rest < 10 ? "0" : "") + rest;
    }
    /// The section playing at `seconds`, or nothing.
    function sectionAt(seconds: real): var {
        let mark = null;
        for (const section of sections) {
            if (section.seconds <= seconds + 1e-6)
                mark = section;
        }
        return mark;
    }
    function measureStartAt(index: int): real {
        if (measureStarts.length === 0)
            return 0;
        const clamped = Math.max(0, Math.min(measureStarts.length - 1, index));
        return Number(measureStarts[clamped]);
    }
    function measureEndAt(index: int): real {
        if (measureStarts.length === 0)
            return duration;
        const clamped = Math.max(0, Math.min(measureStarts.length - 1, index));
        const start = Number(measureStarts[clamped]);
        const end = clamped + 1 < measureStarts.length
                    ? Number(measureStarts[clamped + 1])
                    : duration;
        return Math.max(start, end);
    }
    function measureAtSeconds(seconds: real): int {
        if (measureStarts.length === 0)
            return -1;
        let at = 0;
        for (let index = 0; index < measureStarts.length; ++index) {
            if (Number(measureStarts[index]) <= seconds + 1e-3)
                at = index;
            else
                break;
        }
        return at;
    }
    function snapStartMeasure(seconds: real, maxMeasure: int): int {
        if (measureStarts.length === 0)
            return -1;
        const limit = Math.max(0, Math.min(measureStarts.length - 1, maxMeasure));
        let best = 0;
        let bestDist = Math.abs(seconds - measureStartAt(0));
        for (let index = 1; index <= limit; ++index) {
            const dist = Math.abs(seconds - measureStartAt(index));
            if (dist < bestDist) {
                bestDist = dist;
                best = index;
            }
        }
        return best;
    }
    function snapEndMeasure(seconds: real, minMeasure: int): int {
        if (measureStarts.length === 0)
            return -1;
        const floor = Math.max(0, Math.min(measureStarts.length - 1, minMeasure));
        let best = floor;
        let bestDist = Math.abs(seconds - measureEndAt(floor));
        for (let index = floor + 1; index < measureStarts.length; ++index) {
            const dist = Math.abs(seconds - measureEndAt(index));
            if (dist <= bestDist) {
                bestDist = dist;
                best = index;
            }
        }
        return best;
    }
    function clearLoopPreview() {
        draggingHandle = "";
        previewFirstMeasure = -1;
        previewLastMeasure = -1;
        dragBaseFirstMeasure = -1;
        dragBaseLastMeasure = -1;
        savedPreviewFirstMeasure = -1;
        savedPreviewLastMeasure = -1;
    }
    function beginHandleDrag(which: string) {
        if (!loopHandlesVisible || activeFirstMeasure < 0 || activeLastMeasure < activeFirstMeasure)
            return;
        draggingHandle = which;
        savedPreviewFirstMeasure = previewFirstMeasure;
        savedPreviewLastMeasure = previewLastMeasure;
        dragBaseFirstMeasure = activeFirstMeasure;
        dragBaseLastMeasure = activeLastMeasure;
        previewFirstMeasure = activeFirstMeasure;
        previewLastMeasure = activeLastMeasure;
    }
    function updateHandleDrag(which: string, rootX: real) {
        if (draggingHandle !== which || !loopHandlesVisible)
            return;
        const seconds = secondsAt(rootX);
        if (which === "start") {
            const snapped = snapStartMeasure(seconds, previewLastMeasure);
            if (snapped >= 0 && snapped !== previewFirstMeasure) {
                previewFirstMeasure = snapped;
                loopRangePreview(previewFirstMeasure, previewLastMeasure);
            }
        } else if (which === "end") {
            const snapped = snapEndMeasure(seconds, previewFirstMeasure);
            if (snapped >= 0 && snapped !== previewLastMeasure) {
                previewLastMeasure = snapped;
                loopRangePreview(previewFirstMeasure, previewLastMeasure);
            }
        }
    }
    function commitHandleDrag(which: string) {
        if (draggingHandle !== which)
            return;
        const first = previewFirstMeasure;
        const last = previewLastMeasure;
        const savedFirst = savedPreviewFirstMeasure;
        const savedLast = savedPreviewLastMeasure;
        const changed = first >= 0 && last >= first
                        && (first !== dragBaseFirstMeasure || last !== dragBaseLastMeasure);
        draggingHandle = "";
        dragBaseFirstMeasure = -1;
        dragBaseLastMeasure = -1;
        savedPreviewFirstMeasure = -1;
        savedPreviewLastMeasure = -1;
        if (!changed) {
            previewFirstMeasure = savedFirst;
            previewLastMeasure = savedLast;
            return;
        }
        loopMeasuresAdjusted(first, last);
    }
    function cancelHandleDrag(which: string) {
        if (draggingHandle !== which)
            return;
        const wasChanged = previewFirstMeasure !== savedPreviewFirstMeasure
                           || previewLastMeasure !== savedPreviewLastMeasure;
        draggingHandle = "";
        previewFirstMeasure = savedPreviewFirstMeasure;
        previewLastMeasure = savedPreviewLastMeasure;
        dragBaseFirstMeasure = -1;
        dragBaseLastMeasure = -1;
        savedPreviewFirstMeasure = -1;
        savedPreviewLastMeasure = -1;
        if (wasChanged && activeFirstMeasure >= 0 && activeLastMeasure >= activeFirstMeasure)
            loopRangePreview(activeFirstMeasure, activeLastMeasure);
    }
    function stepHandle(which: string, delta: int) {
        if (!loopHandlesVisible || activeFirstMeasure < 0 || activeLastMeasure < activeFirstMeasure)
            return;
        let first = activeFirstMeasure;
        let last = activeLastMeasure;
        if (which === "start")
            first = Math.max(0, Math.min(last, first + delta));
        else if (which === "end")
            last = Math.max(first, Math.min(measureCount - 1, last + delta));
        if (first === activeFirstMeasure && last === activeLastMeasure)
            return;
        previewFirstMeasure = first;
        previewLastMeasure = last;
        loopRangePreview(first, last);
        loopMeasuresAdjusted(first, last);
    }
    function jumpHandle(which: string, toStart: bool) {
        if (!loopHandlesVisible || activeFirstMeasure < 0 || activeLastMeasure < activeFirstMeasure)
            return;
        let first = activeFirstMeasure;
        let last = activeLastMeasure;
        if (which === "start")
            first = toStart ? 0 : last;
        else if (which === "end")
            last = toStart ? first : measureCount - 1;
        if (first === activeFirstMeasure && last === activeLastMeasure)
            return;
        previewFirstMeasure = first;
        previewLastMeasure = last;
        loopRangePreview(first, last);
        loopMeasuresAdjusted(first, last);
    }

    onLoopingChanged: clearLoopPreview()
    onLoopFromChanged: clearLoopPreview()
    onLoopToChanged: clearLoopPreview()
    onMeasureStartsChanged: clearLoopPreview()
    onEnabledChanged: {
        if (!enabled)
            clearLoopPreview();
    }

    readonly property real sectionHeight: enabled && displayLabels > 0 ? (displayCompact ? 12 : 20) : 0
    implicitHeight: displayCompact ? (displayLabels > 0 ? 24 : 14) : 64
    // Tab reaches it (ADR-0235).
    activeFocusOnTab: true
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Position in the song")

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)) {
            root.showOptions(root.xAt(root.position), height);
            event.accepted = true;
            return;
        }
        const plain = event.modifiers === Qt.NoModifier || event.modifiers === Qt.KeypadModifier;
        if (!plain)
            return;
        if (event.key === Qt.Key_Left || event.key === Qt.Key_Right)
            root.seekRequested(root.stepFrom(root.position, event.key === Qt.Key_Right));
        else if (event.key === Qt.Key_Home)
            root.seekRequested(0);
        else if (event.key === Qt.Key_End)
            root.seekRequested(root.duration);
        else
            return;
        event.accepted = true;
    }

    // Only Tab gives it the keyboard: the ring shows for it.
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSmall
        color: "transparent"
        border.width: 2
        border.color: Theme.lilac
        visible: root.activeFocus
    }

    readonly property bool needsProfile: enabled && (mode < 2 || optionsLoader.active) && document !== null
    onNeedsProfileChanged: resample.restart()
    Timer {
        id: resample
        interval: 50
        onTriggered: profile.levels = root.needsProfile
                     ? profile.sample(root.document, Math.ceil(root.reach / 3)) : []
    }
    Connections {
        target: root.document
        function onSequenceChanged() { resample.restart(); }
    }
    onDocumentChanged: resample.restart()
    onReachChanged: resample.restart()
    Item {
        x: root.insetStart
        y: root.sectionHeight
        width: root.reach
        height: Math.max(1, root.height - y)
        visible: root.enabled

        SongProfile {
            id: profile
            anchors.fill: parent
            mode: root.displayMode
            ink: Qt.alpha(Theme.pearl, 0.4)
        }
        Item {
            visible: root.displayHighlight
            clip: true
            width: parent.width * Math.min(1, root.position / root.span)
            height: parent.height
            SongProfile {
                width: root.reach
                height: parent.height
                levels: profile.levels
                mode: root.displayMode
                ink: Theme.lilac
            }
        }
    }

    // A tick where each measure starts.
    Repeater {
        model: root.enabled && root.displayMode === 3 ? root.ticks : []

        delegate: Rectangle {
            required property real modelData
            required property int index

            x: Math.round(root.xAt(modelData))
            y: root.lineY - height / 2
            width: 1
            height: (index + 1) % 4 === 0 ? 11 : 6
            color: Qt.alpha(Theme.lilac, 0.55)
        }
    }

    // Where the caret's measure starts.
    Rectangle {
        objectName: "caretTick"

        visible: root.enabled && root.caretSeconds >= 0
        x: Math.round(root.xAt(root.caretSeconds)) - 1
        y: root.lineY - 13
        width: 2
        height: 12
        radius: 1
        color: Theme.pearl
    }

    // The A-B loop: A to B, or a mark at A while B is still to come.
    Rectangle {
        objectName: "loopBand"

        visible: root.enabled && (root.looping || root.loopMarked)
        x: root.loopStartX - (root.looping ? 0 : 1)
        width: root.looping ? Math.max(2, root.loopEndX - root.loopStartX) : 2
        y: root.lineY - height / 2
        height: 8
        radius: root.looping ? 2 : 1
        color: Qt.alpha(Theme.pearl, root.looping ? 0.34 : 0.8)
        border.width: root.looping ? 1 : 0
        border.color: Qt.alpha(Theme.pearl, 0.8)
    }

    // With no named sections, use a time ruler. Only create marks that
    // fit on screen, even for long recordings.
    Repeater {
        id: timeMarks

        readonly property real step: Math.max(1, Math.ceil(root.duration * 100 / root.reach))
        model: root.enabled && root.displayLabels > 0 && !root.sections.length ? Math.floor(root.duration / step) : 0

        delegate: PlainLabel {
            required property int index

            objectName: "timeMark" + index
            readonly property real seconds: index * timeMarks.step
            x: root.xAt(seconds)
            y: 0
            text: root.clock(seconds)
            font.pixelSize: Theme.fontCaption
            color: Theme.pearlSoft
        }
    }

    // A name spans at most the space before the next section. A short
    // section keeps its inlay and full hover text even if the name cannot fit.
    Repeater {
        model: root.enabled ? root.sections : []

        delegate: Rectangle {
            id: section

            required property var modelData
            required property int index
            readonly property real endX: index + 1 < root.sections.length
                                         ? root.xAt(root.sections[index + 1].seconds)
                                         : root.width - root.inset

            x: root.xAt(modelData.seconds)
            y: 0
            width: 1
            height: root.height
            color: Theme.nightLine

            Rectangle {
                visible: root.displayMode === 2
                x: 2
                y: root.sectionHeight
                height: Math.max(1, root.height - y - 1)
                width: Math.max(0, section.endX - section.x - 4)
                radius: 2
                color: Qt.alpha(Theme.pearl, 0.13)
                Rectangle {
                    visible: root.displayHighlight
                    width: Math.min(parent.width, Math.max(0, root.xAt(root.position) - section.x - 2))
                    height: parent.height
                    radius: 2
                    color: Qt.alpha(Theme.lilac, 0.45)
                }
            }

            PlainLabel {
                objectName: "sectionName" + section.index
                x: 5
                y: 0
                width: Math.max(0, section.endX - section.x - x - 4)
                visible: root.displayLabels > 0 && width >= Theme.fontCaption * 2
                text: (root.displayLabels === 2 ? (root.measureAtSeconds(section.modelData.seconds) + 1) + " · " : "")
                      + section.modelData.name
                elide: Text.ElideRight
                maximumLineCount: 1
                font.pixelSize: Theme.fontCaption
                color: Theme.pearlSoft
            }
        }
    }

    Rectangle {
        visible: root.enabled
        x: root.xAt(root.position) - 1
        width: 2
        height: root.height
        color: Theme.lilac
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 6
            height: 6
            rotation: 45
            color: Theme.lilac
        }
    }

    // Under the pointer: the time there and the section it belongs to.
    Rectangle {
        id: hint

        readonly property real pointerTime: root.secondsAt(area.mouseX)
        readonly property var mark: visible ? root.sectionAt(pointerTime) : null
        readonly property real seconds: mark && !area.pressed && area.overNames(area.mouseY)
                                        ? mark.seconds : pointerTime

        visible: root.enabled && (area.containsMouse || area.pressed)
        x: Math.max(4, Math.min(root.width - width - 4, area.mouseX - width / 2))
        y: root.lineY - height - 10
        width: Math.max(14, Math.min(root.width - 8, hintLabel.implicitWidth + 14))
        height: 22
        radius: Theme.radiusSmall
        color: Theme.night
        border.color: Theme.nightLine

        PlainLabel {
            id: hintLabel

            anchors.centerIn: parent
            width: parent.width - 14
            elide: Text.ElideRight
            text: root.clock(hint.seconds) + (hint.mark ? "  ·  " + hint.mark.name : "")
            font.pixelSize: Theme.fontCaption
            font.features: {
                "tnum": 1
            }
            color: Theme.pearl
        }
    }

    MouseArea {
        id: area

        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        enabled: root.enabled
        hoverEnabled: true
        preventStealing: true
        // The name jumps to the section start. Dragging or clicking on
        // the string itself still seeks to the exact pointer position.
        function overNames(pointerY: real): bool {
            return pointerY < root.sectionHeight;
        }
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) {
                root.showOptions(mouse.x, mouse.y);
                return;
            }
            const seconds = root.secondsAt(mouse.x);
            const mark = overNames(mouse.y) ? root.sectionAt(seconds) : null;
            root.seekRequested(mark ? mark.seconds : seconds);
        }
        onPositionChanged: mouse => {
            if (pressedButtons & Qt.LeftButton)
                root.seekRequested(root.secondsAt(mouse.x));
        }
    }

    component LoopHandle: Item {
        id: handle

        required property string which
        required property real boundaryX
        required property int measureIndex
        required property string label

        property real pressRootX: 0
        property real pressBoundaryX: 0

        readonly property bool dragging: root.draggingHandle === which
        readonly property bool hot: handleArea.containsMouse || handleArea.pressed || activeFocus

        visible: root.loopHandlesVisible
        enabled: visible
        width: 12
        height: 16
        y: Math.round(root.lineY - height / 2)
        activeFocusOnTab: visible
        Accessible.role: Accessible.Slider
        Accessible.name: label
        ToolTip.visible: visible && (handleArea.containsMouse || handleArea.pressed || activeFocus)
        ToolTip.delay: handleArea.pressed ? 0 : Theme.tipDelay
        ToolTip.text: label

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Escape && handle.dragging) {
                root.cancelHandleDrag(handle.which);
                event.accepted = true;
                return;
            }
            const plain = event.modifiers === Qt.NoModifier || event.modifiers === Qt.KeypadModifier;
            if (!plain)
                return;
            if (event.key === Qt.Key_Left)
                root.stepHandle(handle.which, -1);
            else if (event.key === Qt.Key_Right)
                root.stepHandle(handle.which, 1);
            else if (event.key === Qt.Key_Home)
                root.jumpHandle(handle.which, true);
            else if (event.key === Qt.Key_End)
                root.jumpHandle(handle.which, false);
            else
                return;
            event.accepted = true;
        }

        Rectangle {
            objectName: handle.which === "start" ? "loopStartGrip" : "loopEndGrip"
            width: handle.hot ? 6 : 5
            height: handle.hot ? 14 : 12
            radius: 2
            x: Math.max(0, Math.min(parent.width - width,
                                    handle.boundaryX - handle.x - width / 2))
            y: Math.round((parent.height - height) / 2)
            color: handle.dragging || handle.activeFocus
                   ? Theme.accent
                   : handleArea.containsMouse ? Theme.lilac : Theme.pearl
            border.width: handle.activeFocus ? 2 : 1
            border.color: handle.activeFocus ? Theme.pearl : Theme.night
        }

        MouseArea {
            id: handleArea

            anchors.fill: parent
            enabled: handle.enabled
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SizeHorCursor
            // The parent handle carries the accessible role, name and Tab stop (ADR-0235).
            Accessible.ignored: true

            onPressed: mouse => {
                handle.forceActiveFocus(Qt.MouseFocusReason);
                handle.pressRootX = mapToItem(root, mouse.x, mouse.y).x;
                handle.pressBoundaryX = handle.boundaryX;
                root.beginHandleDrag(handle.which);
            }
            onPositionChanged: mouse => {
                if (!pressed || !handle.dragging)
                    return;
                const currentRootX = mapToItem(root, mouse.x, mouse.y).x;
                root.updateHandleDrag(handle.which,
                                      handle.pressBoundaryX + (currentRootX - handle.pressRootX));
            }
            onReleased: root.commitHandleDrag(handle.which)
            onCanceled: root.cancelHandleDrag(handle.which)
        }
    }

    LoopHandle {
        id: loopStartHandle

        objectName: "loopStartHandle"
        which: "start"
        boundaryX: root.loopStartX
        measureIndex: root.activeFirstMeasure
        x: Math.min(root.loopStartX - width / 2, root.loopMidX - width)
        label: qsTr("Loop start, measure %1").arg(Math.max(0, measureIndex) + 1)
    }

    LoopHandle {
        id: loopEndHandle

        objectName: "loopEndHandle"
        which: "end"
        boundaryX: root.loopEndX
        measureIndex: root.activeLastMeasure
        x: Math.max(root.loopEndX - width / 2, root.loopMidX)
        label: qsTr("Loop end, measure %1").arg(Math.max(0, measureIndex) + 1)
    }
}
