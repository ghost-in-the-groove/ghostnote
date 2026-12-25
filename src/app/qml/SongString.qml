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

    // Settings changes them too, so each is kept as it changes.
    function keep(name: string) {
        if (store.item)
            store.item[name] = root[name];
    }
    onModeChanged: keep("mode")
    onCompactChanged: keep("compact")
    onLabelsChanged: keep("labels")
    onNumbersChanged: keep("numbers")
    onHighlightChanged: keep("highlight")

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
            onClosed: optionsLoader.active = false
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
    /// The sections along the song as it plays: a list of { name, seconds },
    /// one every time a section starts; an empty name where a repeat goes back
    /// before the first.
    property var sections: []
    /// What rides the string at the position: the number of the measure there.
    property string marker
    /// Where the caret's measure starts, in seconds: a taller tick; negative
    /// for none.
    property real caretSeconds: -1
    /// The measures as they are played, from the document; a test gives its
    /// own. Sections and loop handles show written numbers, as the score does.
    property playedMeasures playedMeasures: document?.playedMeasures ?? noPlayedMeasures
    property playedMeasures noPlayedMeasures
    readonly property int playedMeasureCount: playedMeasures.count
    /// A tick every so many played measures, so that they stand apart.
    readonly property int tickStep: {
        const room = Math.max(1, Math.floor(width / 12));
        let step = 1;
        while (playedMeasureCount / step > room)
            step *= 2;
        return step;
    }
    readonly property var ticks: playedMeasures.startsEvery(tickStep).slice(1)
    readonly property int tickCount: ticks.length
    /// Whether playback has left the start: the string is lit up to it then.
    readonly property bool moved: position > 0

    signal seekRequested(real seconds)
    signal loopRangePreview(int firstPlayed, int lastPlayed)
    signal loopMeasuresAdjusted(int firstPlayed, int lastPlayed)

    readonly property bool loopHandlesVisible: root.enabled && root.looping
                                               && root.playedMeasureCount > 0
    property string draggingHandle: ""
    property int previewFirstPlayed: -1
    property int previewLastPlayed: -1
    property int dragBaseFirstPlayed: -1
    property int dragBaseLastPlayed: -1
    property int savedPreviewFirstPlayed: -1
    property int savedPreviewLastPlayed: -1
    /// The first and last played measure of the A-B loop, or nothing.
    readonly property var loopedPlayedMeasures: looping
                                                ? playedMeasures.playedMeasuresIn(loopFrom, loopTo)
                                                : []
    readonly property int baseFirstPlayed: loopedPlayedMeasures.length === 2
                                           ? loopedPlayedMeasures[0] : -1
    readonly property int baseLastPlayed: loopedPlayedMeasures.length === 2
                                          ? loopedPlayedMeasures[1] : -1
    readonly property bool hasPreview: previewFirstPlayed >= 0
                                       && previewLastPlayed >= previewFirstPlayed
                                       && previewLastPlayed < playedMeasureCount
    readonly property int activeFirstPlayed: hasPreview ? previewFirstPlayed : baseFirstPlayed
    readonly property int activeLastPlayed: hasPreview ? previewLastPlayed : baseLastPlayed
    readonly property real shownLoopFrom: hasPreview ? playedMeasures.startOf(previewFirstPlayed)
                                                     : loopFrom
    readonly property real shownLoopTo: hasPreview ? playedMeasures.endOf(previewLastPlayed)
                                                   : loopTo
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
    /// The number the score gives the written measure that played measure
    /// `played` is, from 1.
    function writtenNumber(played: int): int {
        return Math.max(0, playedMeasures.writtenMeasureOf(played)) + 1;
    }
    function clearLoopPreview() {
        draggingHandle = "";
        previewFirstPlayed = -1;
        previewLastPlayed = -1;
        dragBaseFirstPlayed = -1;
        dragBaseLastPlayed = -1;
        savedPreviewFirstPlayed = -1;
        savedPreviewLastPlayed = -1;
    }
    function beginHandleDrag(which: string) {
        if (!loopHandlesVisible || activeFirstPlayed < 0 || activeLastPlayed < activeFirstPlayed)
            return;
        draggingHandle = which;
        savedPreviewFirstPlayed = previewFirstPlayed;
        savedPreviewLastPlayed = previewLastPlayed;
        dragBaseFirstPlayed = activeFirstPlayed;
        dragBaseLastPlayed = activeLastPlayed;
        previewFirstPlayed = activeFirstPlayed;
        previewLastPlayed = activeLastPlayed;
    }
    function updateHandleDrag(which: string, rootX: real) {
        if (draggingHandle !== which || !loopHandlesVisible)
            return;
        const seconds = secondsAt(rootX);
        if (which === "start") {
            const snapped = playedMeasures.nearestStart(seconds, previewLastPlayed);
            if (snapped >= 0 && snapped !== previewFirstPlayed) {
                previewFirstPlayed = snapped;
                loopRangePreview(previewFirstPlayed, previewLastPlayed);
            }
        } else if (which === "end") {
            const snapped = playedMeasures.nearestEnd(seconds, previewFirstPlayed);
            if (snapped >= 0 && snapped !== previewLastPlayed) {
                previewLastPlayed = snapped;
                loopRangePreview(previewFirstPlayed, previewLastPlayed);
            }
        }
    }
    function commitHandleDrag(which: string) {
        if (draggingHandle !== which)
            return;
        const first = previewFirstPlayed;
        const last = previewLastPlayed;
        const savedFirst = savedPreviewFirstPlayed;
        const savedLast = savedPreviewLastPlayed;
        const changed = first >= 0 && last >= first
                        && (first !== dragBaseFirstPlayed || last !== dragBaseLastPlayed);
        draggingHandle = "";
        dragBaseFirstPlayed = -1;
        dragBaseLastPlayed = -1;
        savedPreviewFirstPlayed = -1;
        savedPreviewLastPlayed = -1;
        if (!changed) {
            previewFirstPlayed = savedFirst;
            previewLastPlayed = savedLast;
            return;
        }
        loopMeasuresAdjusted(first, last);
    }
    function cancelHandleDrag(which: string) {
        if (draggingHandle !== which)
            return;
        const wasChanged = previewFirstPlayed !== savedPreviewFirstPlayed
                           || previewLastPlayed !== savedPreviewLastPlayed;
        draggingHandle = "";
        previewFirstPlayed = savedPreviewFirstPlayed;
        previewLastPlayed = savedPreviewLastPlayed;
        dragBaseFirstPlayed = -1;
        dragBaseLastPlayed = -1;
        savedPreviewFirstPlayed = -1;
        savedPreviewLastPlayed = -1;
        if (wasChanged && activeFirstPlayed >= 0 && activeLastPlayed >= activeFirstPlayed)
            loopRangePreview(activeFirstPlayed, activeLastPlayed);
    }
    function stepHandle(which: string, delta: int) {
        if (!loopHandlesVisible || activeFirstPlayed < 0 || activeLastPlayed < activeFirstPlayed)
            return;
        let first = activeFirstPlayed;
        let last = activeLastPlayed;
        if (which === "start")
            first = Math.max(0, Math.min(last, first + delta));
        else if (which === "end")
            last = Math.max(first, Math.min(playedMeasureCount - 1, last + delta));
        if (first === activeFirstPlayed && last === activeLastPlayed)
            return;
        previewFirstPlayed = first;
        previewLastPlayed = last;
        loopRangePreview(first, last);
        loopMeasuresAdjusted(first, last);
    }
    function jumpHandle(which: string, toStart: bool) {
        if (!loopHandlesVisible || activeFirstPlayed < 0 || activeLastPlayed < activeFirstPlayed)
            return;
        let first = activeFirstPlayed;
        let last = activeLastPlayed;
        if (which === "start")
            first = toStart ? 0 : last;
        else if (which === "end")
            last = toStart ? first : playedMeasureCount - 1;
        if (first === activeFirstPlayed && last === activeLastPlayed)
            return;
        previewFirstPlayed = first;
        previewLastPlayed = last;
        loopRangePreview(first, last);
        loopMeasuresAdjusted(first, last);
    }

    onLoopingChanged: clearLoopPreview()
    onLoopFromChanged: clearLoopPreview()
    onLoopToChanged: clearLoopPreview()
    onPlayedMeasuresChanged: clearLoopPreview()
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
            root.seekRequested(root.playedMeasures.stepFrom(root.position,
                                                            event.key === Qt.Key_Right));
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
                visible: root.displayMode === 2 && section.modelData.name.length > 0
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
                         && section.modelData.name.length > 0
                text: (root.displayLabels === 2
                       ? root.writtenNumber(root.playedMeasures.playedMeasureAt(
                             section.modelData.seconds)) + " · "
                       : "") + section.modelData.name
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
            text: root.clock(hint.seconds) + (hint.mark?.name ? "  ·  " + hint.mark.name : "")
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
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        // The name jumps to the section start. Dragging or clicking on
        // the string itself still seeks to the exact pointer position.
        function overNames(pointerY: real): bool {
            return pointerY < root.sectionHeight;
        }
        // A click slips by a pixel or two, and is no drag.
        property real pressedX: 0
        property bool moved: false
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) {
                root.showOptions(mouse.x, mouse.y);
                return;
            }
            pressedX = mouse.x;
            moved = false;
            const seconds = root.secondsAt(mouse.x);
            const mark = overNames(mouse.y) ? root.sectionAt(seconds) : null;
            root.seekRequested(mark ? mark.seconds : seconds);
        }
        onPositionChanged: mouse => {
            if (!(pressedButtons & Qt.LeftButton) || (!moved && Math.abs(mouse.x - pressedX) < 3))
                return;
            moved = true;
            root.seekRequested(root.secondsAt(mouse.x));
        }
    }

    component LoopHandle: Item {
        id: handle

        required property string which
        required property real boundaryX
        required property int playedMeasure
        required property string label

        property real pressRootX: 0
        property real pressBoundaryX: 0
        property bool moved: false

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
                handle.moved = false;
                root.beginHandleDrag(handle.which);
            }
            onPositionChanged: mouse => {
                if (!pressed || !handle.dragging)
                    return;
                const currentRootX = mapToItem(root, mouse.x, mouse.y).x;
                if (!handle.moved && Math.abs(currentRootX - handle.pressRootX) < 3)
                    return;
                handle.moved = true;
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
        playedMeasure: root.activeFirstPlayed
        x: Math.min(root.loopStartX - width / 2, root.loopMidX - width)
        label: qsTr("Loop start, measure %1").arg(root.writtenNumber(playedMeasure))
    }

    LoopHandle {
        id: loopEndHandle

        objectName: "loopEndHandle"
        which: "end"
        boundaryX: root.loopEndX
        playedMeasure: root.activeLastPlayed
        x: Math.max(root.loopEndX - width / 2, root.loopMidX)
        label: qsTr("Loop end, measure %1").arg(root.writtenNumber(playedMeasure))
    }
}
