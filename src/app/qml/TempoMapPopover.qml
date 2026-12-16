// SPDX-License-Identifier: AGPL-3.0-or-later
// The written tempo map opened from the transport BPM readout (SE-22, SE-23):
// distinguishes written tempo, practice speed and effective playback BPM, draws
// the song's written tempo curve and supports precise adding, editing and
// removing of tempo points in an accessible table.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    required property AudioController playback
    required property int currentMeasure

    property string editorMode: "" // "", "add", "edit"
    property int editingRow: -1
    property bool editingInitial: false
    property string editorMeasureText: ""
    property string editorBpmText: ""
    property int editorBeatDenom: 4
    property bool editorBeatDotted: false
    property bool editorGradual: false
    property string errorMessage: ""
    property string conflictMessage: ""
    property bool _syncingEditor: false

    /// Moves both the caret and playback to the start of 0-based `measureIndex`.
    function jumpToMeasure(measureIndex: int) {
        if (!document || measureIndex < 0 || measureIndex >= document.measureCount)
            return;
        document.caretToMeasure(measureIndex);
        const seconds = document.measureStart(measureIndex);
        if (playback && seconds >= 0)
            playback.seek(seconds);
    }

    function clearFeedback() {
        errorMessage = "";
        conflictMessage = "";
    }

    function clearEditor() {
        _syncingEditor = true;
        editorMode = "";
        editingRow = -1;
        editingInitial = false;
        editorMeasureText = "";
        editorBpmText = "";
        editorBeatDenom = 4;
        editorBeatDotted = false;
        editorGradual = false;
        measureField.text = "";
        bpmField.text = "";
        beatPicker.currentIndex = -1;
        _syncingEditor = false;
        clearFeedback();
    }

    function openAddEditor() {
        _syncingEditor = true;
        editorMode = "add";
        editingRow = -1;
        editingInitial = false;
        editorMeasureText = String(tempoModel.defaultNewMeasureNumber());
        editorBpmText = tempoModel.currentWrittenBpmText;
        editorBeatDenom = tempoModel.currentBeatDenominator;
        editorBeatDotted = tempoModel.currentBeatDotted;
        editorGradual = false;
        measureField.text = editorMeasureText;
        bpmField.text = editorBpmText;
        beatPicker.currentIndex = tempoModel.beatUnitOptionIndex(editorBeatDenom, editorBeatDotted);
        _syncingEditor = false;
        clearFeedback();
        bpmField.forceActiveFocus();
        bpmField.selectAll();
    }

    function openEditRow(row: int, measureNumber: int, beatDenominator: int, beatDotted: bool,
                         writtenBpmText: string, gradual: bool, isFirst: bool) {
        _syncingEditor = true;
        editorMode = "edit";
        editingRow = row;
        editingInitial = isFirst;
        editorMeasureText = String(measureNumber);
        editorBpmText = writtenBpmText;
        editorBeatDenom = beatDenominator;
        editorBeatDotted = beatDotted;
        editorGradual = gradual;
        measureField.text = editorMeasureText;
        bpmField.text = editorBpmText;
        beatPicker.currentIndex = tempoModel.beatUnitOptionIndex(beatDenominator, beatDotted);
        _syncingEditor = false;
        clearFeedback();
    }

    function openEditRowByIndex(row: int) {
        if (row < 0 || row >= tempoModel.count)
            return;
        const measureNumber = Number(tempoModel.data(tempoModel.index(row, 0), TempoMapModel.MeasureNumberRole));
        const beatDenominator = Number(tempoModel.data(tempoModel.index(row, 0), TempoMapModel.BeatDenominatorRole));
        const beatDotted = Boolean(tempoModel.data(tempoModel.index(row, 0), TempoMapModel.BeatDottedRole));
        const writtenBpmText = String(tempoModel.data(tempoModel.index(row, 0), TempoMapModel.WrittenBpmTextRole));
        const gradual = Boolean(tempoModel.data(tempoModel.index(row, 0), TempoMapModel.GradualRole));
        const isFirst = Boolean(tempoModel.data(tempoModel.index(row, 0), TempoMapModel.FirstRole));
        openEditRow(row, measureNumber, beatDenominator, beatDotted, writtenBpmText, gradual, isFirst);
    }

    function auditionStartMeasure() {
        if (!document || document.measureCount <= 0)
            return 0;
        if (editorMode === "edit" && editingRow >= 0) {
            const parsed = parseInt(measureField.text, 10);
            if (!isNaN(parsed))
                return Math.max(0, Math.min(parsed - 1, document.measureCount - 1));
        }
        if (tempoModel.activePointIndex >= 0) {
            const idx = tempoModel.index(tempoModel.activePointIndex, 0);
            const activeMeasure = Number(tempoModel.data(idx, TempoMapModel.MeasureIndexRole));
            if (!isNaN(activeMeasure))
                return Math.max(0, Math.min(activeMeasure, document.measureCount - 1));
        }
        return Math.max(0, Math.min(currentMeasure, document.measureCount - 1));
    }

    function auditionPassage() {
        if (!document || !playback)
            return;
        if (playback.playingSong) {
            playback.togglePlayback();
            return;
        }
        const targetMeasure = auditionStartMeasure();
        document.caretToMeasure(targetMeasure);
        const seconds = document.measureStart(targetMeasure);
        if (seconds >= 0)
            playback.seek(seconds);
        playback.togglePlayback();
    }

    function submitEditor(replaceExisting: bool) {
        if (editorMode === "")
            return;
        const reply = editorMode === "add"
                      ? tempoModel.addPoint(measureField.text, bpmField.text, editorBeatDenom,
                                            editorBeatDotted, editorGradual, replaceExisting)
                      : tempoModel.updatePoint(editingRow, measureField.text, bpmField.text,
                                               editorBeatDenom, editorBeatDotted, editorGradual,
                                               replaceExisting);
        if (reply.ok === true) {
            clearEditor();
            return;
        }
        if (reply.occupied === true) {
            errorMessage = "";
            conflictMessage = reply.message ?? "";
            return;
        }
        conflictMessage = "";
        errorMessage = reply.message ?? "";
    }

    function removeRow(row: int) {
        const reply = tempoModel.removePoint(row);
        if (reply.ok === true) {
            clearEditor();
        } else if (reply.message && reply.message.length > 0) {
            errorMessage = reply.message;
        }
    }

    width: Math.min(520, (parent ? parent.width : 520) - 16)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    onDocumentChanged: clearEditor()
    onClosed: clearEditor()

    TempoMapModel {
        id: tempoModel

        objectName: "tempoMapModel"
        document: root.document
        active: root.opened
        currentMeasure: root.currentMeasure
    }

    contentItem: ColumnLayout {
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("Written tempo map")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }
            TextButton {
                objectName: "tempoMapAuditionButton"
                iconPath: root.playback && root.playback.playingSong ? Icons.pause : Icons.play
                text: root.playback && root.playback.playingSong ? qsTr("Stop") : qsTr("Audition")
                onClicked: root.auditionPassage()
            }
            TextButton {
                objectName: "tempoMapAddButton"
                iconPath: Icons.plus
                text: qsTr("Add point")
                onClicked: root.openAddEditor()
            }
            IconButton {
                objectName: "tempoMapClose"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        // Written tempo, practice speed and effective playback rate at the current position.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                objectName: "tempoMapWritten"
                Layout.fillWidth: true
                implicitHeight: writtenColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.bar
                border.color: Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Written tempo: %1, %2 beats per minute")
                                 .arg(tempoModel.currentBeatLabel)
                                 .arg(tempoModel.currentWrittenBpmText)

                ColumnLayout {
                    id: writtenColumn

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: qsTr("Written")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        spacing: 4

                        MusicSymbol {
                            symbol: tempoModel.currentBeatSymbol
                            size: 16
                            color: Theme.ink
                        }
                        Label {
                            text: "= " + tempoModel.currentWrittenBpmText + " BPM"
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontSmall
                            font.features: {
                                "tnum": 1
                            }
                            font.weight: Font.DemiBold
                            color: Theme.ink
                        }
                    }
                }
            }

            Rectangle {
                objectName: "tempoMapSpeed"
                Layout.fillWidth: true
                implicitHeight: speedColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.bar
                border.color: Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Practice speed: %1 percent").arg(tempoModel.practiceSpeed)

                ColumnLayout {
                    id: speedColumn

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: qsTr("Practice speed")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                    Label {
                        text: qsTr("%1 %").arg(tempoModel.practiceSpeed)
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        font.features: {
                            "tnum": 1
                        }
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                }
            }

            Rectangle {
                objectName: "tempoMapEffective"
                Layout.fillWidth: true
                implicitHeight: effectiveColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.bar
                border.color: Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Effective playback tempo: %1 beats per minute")
                                 .arg(tempoModel.currentEffectiveBpmText)

                ColumnLayout {
                    id: effectiveColumn

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: qsTr("Playback")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                    Label {
                        text: qsTr("%1 BPM").arg(tempoModel.currentEffectiveBpmText)
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        font.features: {
                            "tnum": 1
                        }
                        font.weight: Font.DemiBold
                        color: tempoModel.practiceSpeed === 100 ? Theme.ink : Theme.accentInk
                    }
                }
            }
        }

        // Whole-song written tempo graph: click to select/seek, drag horizontally & vertically
        // with zero-rebuild live preview, double-click to add a point.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 136
            radius: Theme.radiusSmall
            color: Theme.bar
            border.color: Theme.line

            TempoMapGraph {
                id: graph

                objectName: "tempoMapGraph"
                anchors.fill: parent
                model: tempoModel
                selectedRow: root.editorMode === "edit" ? root.editingRow : -1
                lineColor: Theme.accentInk
                areaColor: Theme.accentWash
                gridColor: Theme.line
                cursorColor: Theme.playbackInk
                textColor: Theme.inkSoft
                activePointColor: Theme.accent
                surfaceColor: Theme.surface
                borderColor: Theme.line
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Written tempo map graph, %n measures", "",
                                      tempoModel.measureCount)

                MouseArea {
                    id: graphMouseArea

                    property int pressedPoint: -1
                    property int hoveredPoint: -1
                    property real pressX: 0
                    property real pressY: 0
                    property bool dragging: false
                    property bool suppressRelease: false

                    objectName: "tempoMapGraphMouseArea"
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton
                    cursorShape: dragging
                                 ? Qt.ClosedHandCursor
                                 : (hoveredPoint >= 0 ? Qt.SizeAllCursor : Qt.PointingHandCursor)

                    onPressed: mouse => {
                        suppressRelease = false;
                        dragging = false;
                        pressX = mouse.x;
                        pressY = mouse.y;
                        pressedPoint = graph.pointIndexAt(mouse.x, mouse.y);
                    }
                    onPositionChanged: mouse => {
                        if (pressed && pressedPoint >= 0) {
                            if (!dragging && Math.hypot(mouse.x - pressX, mouse.y - pressY) >= 4)
                                dragging = graph.beginDrag(pressedPoint);
                            if (dragging)
                                graph.updateDrag(mouse.x, mouse.y);
                        } else {
                            hoveredPoint = graph.pointIndexAt(mouse.x, mouse.y);
                        }
                    }
                    onReleased: mouse => {
                        if (suppressRelease) {
                            suppressRelease = false;
                            pressedPoint = -1;
                            dragging = false;
                            return;
                        }
                        if (dragging) {
                            const row = pressedPoint;
                            const reply = graph.commitDrag();
                            dragging = false;
                            pressedPoint = -1;
                            if (reply.ok === false && reply.message && reply.message.length > 0) {
                                root.errorMessage = reply.message;
                            } else {
                                root.clearFeedback();
                                if (root.editorMode === "edit" && root.editingRow === row)
                                    root.openEditRowByIndex(row);
                            }
                            return;
                        }
                        if (pressedPoint >= 0) {
                            const row = pressedPoint;
                            pressedPoint = -1;
                            const targetMeasure = Number(tempoModel.data(tempoModel.index(row, 0),
                                                                         TempoMapModel.MeasureIndexRole));
                            if (!isNaN(targetMeasure))
                                root.jumpToMeasure(targetMeasure);
                            root.openEditRowByIndex(row);
                            return;
                        }
                        pressedPoint = -1;
                        const targetMeasure = graph.measureAtX(mouse.x);
                        if (targetMeasure >= 0)
                            root.jumpToMeasure(targetMeasure);
                    }
                    onCanceled: {
                        if (dragging)
                            graph.cancelDrag();
                        dragging = false;
                        pressedPoint = -1;
                    }
                    onDoubleClicked: mouse => {
                        suppressRelease = true;
                        if (dragging) {
                            graph.cancelDrag();
                            dragging = false;
                        }
                        pressedPoint = -1;
                        const hit = graph.pointIndexAt(mouse.x, mouse.y);
                        if (hit >= 0) {
                            const mIdx = Number(tempoModel.data(tempoModel.index(hit, 0),
                                                                TempoMapModel.MeasureIndexRole));
                            if (!isNaN(mIdx))
                                root.jumpToMeasure(mIdx);
                            root.openEditRowByIndex(hit);
                            return;
                        }
                        const reply = graph.addPointAtPosition(mouse.x, mouse.y);
                        if (reply.ok === true) {
                            root.clearFeedback();
                            const targetMeasure = graph.measureAtX(mouse.x);
                            if (targetMeasure >= 0)
                                root.jumpToMeasure(targetMeasure);
                        } else if (reply.occupied === true) {
                            root.errorMessage = "";
                            root.conflictMessage = reply.message ?? "";
                        } else if (reply.message && reply.message.length > 0) {
                            root.errorMessage = reply.message;
                        }
                    }
                }
            }
        }

        Label {
            objectName: "tempoMapGraphHint"
            Layout.fillWidth: true
            text: graph.previewActive
                  ? graph.previewLabel
                  : qsTr("Double-click graph to add a point. Drag a point to move or adjust BPM.")
            font.pixelSize: Theme.fontCaption
            color: graph.previewActive ? Theme.accentInk : Theme.inkSoft
            elide: Text.ElideRight
        }

        // Inline point editor for adding or updating a single tempo point cleanly.
        Rectangle {
            id: editorCard

            objectName: "tempoMapEditor"
            Layout.fillWidth: true
            visible: root.editorMode.length > 0
            implicitHeight: editorLayout.implicitHeight + 16
            radius: Theme.radiusSmall
            color: Theme.bar
            border.color: Theme.line

            ColumnLayout {
                id: editorLayout

                anchors.fill: parent
                anchors.margins: 8
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    Label {
                        objectName: "tempoMapEditorTitle"
                        Layout.fillWidth: true
                        text: root.editorMode === "add"
                              ? qsTr("Add tempo point")
                              : root.editingInitial
                                ? qsTr("Edit initial tempo (measure 1)")
                                : qsTr("Edit tempo point")
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    Chip {
                        objectName: "tempoMapHoldChip"
                        text: qsTr("Hold")
                        on: !root.editorGradual
                        tip: qsTr("Keep this tempo steady until the next point")
                        onClicked: {
                            root.editorGradual = false;
                            root.clearFeedback();
                        }
                    }
                    Chip {
                        objectName: "tempoMapGradualChip"
                        text: qsTr("Gradual to next")
                        on: root.editorGradual
                        tip: qsTr("Speed up (accelerando) or slow down (ritardando) to the next point")
                        onClicked: {
                            root.editorGradual = true;
                            root.clearFeedback();
                        }
                    }
                }

                Label {
                    objectName: "tempoMapFinalHoldHint"
                    Layout.fillWidth: true
                    visible: root.editorGradual && root.editorMode === "edit"
                             && tempoModel.isFinalPoint(root.editingRow)
                    text: qsTr("Final point holds until another point exists.")
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    ColumnLayout {
                        Layout.preferredWidth: 74
                        spacing: 3

                        Label {
                            text: qsTr("Measure")
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                        Field {
                            id: measureField

                            objectName: "tempoMapMeasureField"
                            Layout.fillWidth: true
                            readOnly: root.editingInitial
                            enabled: !root.editingInitial
                            placeholderText: "1"
                            Accessible.name: qsTr("Measure number")
                            onTextChanged: {
                                if (root._syncingEditor)
                                    return;
                                root.editorMeasureText = text;
                                root.clearFeedback();
                            }
                            onAccepted: root.submitEditor(false)
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Label {
                            text: qsTr("Beat unit")
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                        Picker {
                            id: beatPicker

                            objectName: "tempoMapBeatPicker"
                            Layout.fillWidth: true
                            filled: true
                            model: tempoModel.beatUnitOptions
                            textRole: "label"
                            Accessible.name: qsTr("Beat unit")
                            onCurrentIndexChanged: {
                                if (root._syncingEditor || currentIndex < 0)
                                    return;
                                const opts = tempoModel.beatUnitOptions;
                                if (currentIndex < opts.length) {
                                    root.editorBeatDenom = opts[currentIndex].denominator;
                                    root.editorBeatDotted = opts[currentIndex].dotted;
                                    root.clearFeedback();
                                }
                            }
                        }
                    }

                    ColumnLayout {
                        Layout.preferredWidth: 96
                        spacing: 3

                        Label {
                            text: qsTr("BPM")
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                        Field {
                            id: bpmField

                            objectName: "tempoMapBpmField"
                            Layout.fillWidth: true
                            placeholderText: "10–999"
                            Accessible.name: qsTr("Written BPM")
                            onTextChanged: {
                                if (root._syncingEditor)
                                    return;
                                root.editorBpmText = text;
                                root.clearFeedback();
                            }
                            onAccepted: root.submitEditor(false)
                        }
                    }
                }

                Label {
                    objectName: "tempoMapError"
                    Layout.fillWidth: true
                    visible: root.errorMessage.length > 0
                    text: root.errorMessage
                    font.pixelSize: Theme.fontCaption
                    color: Theme.dangerInk
                    wrapMode: Text.WordWrap
                }

                Rectangle {
                    objectName: "tempoMapConflict"
                    Layout.fillWidth: true
                    visible: root.conflictMessage.length > 0
                    implicitHeight: conflictColumn.implicitHeight + 12
                    radius: Theme.radiusSmall
                    color: Theme.surface
                    border.color: Theme.accentInk

                    ColumnLayout {
                        id: conflictColumn

                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 6

                        Label {
                            objectName: "tempoMapConflictText"
                            Layout.fillWidth: true
                            text: root.conflictMessage
                            font.pixelSize: Theme.fontCaption
                            color: Theme.ink
                            wrapMode: Text.WordWrap
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Item {
                                Layout.fillWidth: true
                            }
                            TextButton {
                                objectName: "tempoMapConflictCancelButton"
                                text: qsTr("Keep existing")
                                onClicked: root.conflictMessage = ""
                            }
                            TextButton {
                                objectName: "tempoMapReplaceButton"
                                kind: "main"
                                text: qsTr("Replace")
                                onClicked: root.submitEditor(true)
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Item {
                        Layout.fillWidth: true
                    }
                    TextButton {
                        objectName: "tempoMapCancelButton"
                        text: qsTr("Cancel")
                        onClicked: root.clearEditor()
                    }
                    TextButton {
                        objectName: "tempoMapApplyButton"
                        kind: "main"
                        text: root.editorMode === "add" ? qsTr("Add") : qsTr("Apply")
                        onClicked: root.submitEditor(false)
                    }
                }
            }
        }

        // Standalone error notice when triggered from a table action (e.g. row removal).
        Label {
            objectName: "tempoMapTableError"
            Layout.fillWidth: true
            visible: root.editorMode.length === 0 && root.errorMessage.length > 0
            text: root.errorMessage
            font.pixelSize: Theme.fontCaption
            color: Theme.dangerInk
            wrapMode: Text.WordWrap
        }

        // Column headers for the accessible tempo-point table.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            spacing: 8

            Label {
                Layout.preferredWidth: 74
                text: qsTr("Measure")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Label {
                Layout.preferredWidth: 44
                text: qsTr("Beat")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Written BPM")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Label {
                Layout.preferredWidth: 96
                horizontalAlignment: Text.AlignRight
                text: qsTr("Transition")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Item {
                Layout.preferredWidth: 28
            }
        }

        ListView {
            id: table

            objectName: "tempoMapTable"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Math.max(tempoModel.count, 1) * 32, 192)
            clip: true
            model: tempoModel
            keyNavigationEnabled: true
            activeFocusOnTab: true
            ScrollBar.vertical: Scroll {}

            delegate: AbstractButton {
                id: rowButton

                required property int index
                required property int measureNumber
                required property int measureIndex
                required property string positionLabel
                required property int beatDenominator
                required property bool beatDotted
                required property string beatSymbol
                required property string beatLabel
                required property string writtenBpmText
                required property bool gradual
                required property string transitionLabel
                required property bool first
                required property bool canRemove
                required property int playCount
                required property bool isCurrent

                readonly property bool isEditingRow: root.editorMode === "edit"
                                                     && root.editingRow === index

                width: ListView.view.width
                implicitHeight: 32
                padding: 0
                leftPadding: 10
                rightPadding: 10
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                onClicked: {
                    root.jumpToMeasure(measureIndex);
                    root.openEditRow(index, measureNumber, beatDenominator, beatDotted,
                                     writtenBpmText, gradual, first);
                }
                Accessible.role: Accessible.Button
                Accessible.name: isCurrent
                                 ? qsTr("Measure %1, %2, %3 BPM, %4, current")
                                   .arg(positionLabel)
                                   .arg(beatLabel)
                                   .arg(writtenBpmText)
                                   .arg(transitionLabel)
                                 : qsTr("Measure %1, %2, %3 BPM, %4")
                                   .arg(positionLabel)
                                   .arg(beatLabel)
                                   .arg(writtenBpmText)
                                   .arg(transitionLabel)

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: rowButton.isEditingRow
                           ? Theme.hover
                           : rowButton.isCurrent
                             ? Theme.accentWash
                             : rowButton.down ? Theme.pressed
                                              : rowButton.hovered ? Theme.hover : "transparent"
                    border.width: rowButton.visualFocus || rowButton.isEditingRow ? 1 : 0
                    border.color: Theme.accentInk

                    Rectangle {
                        visible: rowButton.isCurrent
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.margins: 4
                        width: 3
                        radius: 1.5
                        color: Theme.accent
                    }
                }

                contentItem: RowLayout {
                    spacing: 8

                    RowLayout {
                        Layout.preferredWidth: 74
                        spacing: 4

                        Label {
                            text: rowButton.positionLabel
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontSmall
                            font.features: {
                                "tnum": 1
                            }
                            font.weight: rowButton.isCurrent ? Font.DemiBold : Font.Normal
                            color: Theme.ink
                            elide: Text.ElideRight
                        }
                        Label {
                            visible: rowButton.playCount > 1
                            text: "×" + rowButton.playCount
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                    }

                    Item {
                        Layout.preferredWidth: 44
                        implicitHeight: 20

                        MusicSymbol {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            symbol: rowButton.beatSymbol
                            size: 16
                            color: Theme.ink
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: rowButton.writtenBpmText + " BPM"
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        font.features: {
                            "tnum": 1
                        }
                        font.weight: rowButton.isCurrent ? Font.DemiBold : Font.Normal
                        color: Theme.ink
                        elide: Text.ElideRight
                    }

                    Label {
                        Layout.preferredWidth: 96
                        horizontalAlignment: Text.AlignRight
                        text: rowButton.transitionLabel
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        color: rowButton.isCurrent ? Theme.accentInk : Theme.inkSoft
                        elide: Text.ElideRight
                    }

                    Item {
                        Layout.preferredWidth: 28
                        implicitHeight: 28

                        IconButton {
                            objectName: "tempoMapRemoveRow"
                            anchors.centerIn: parent
                            visible: rowButton.canRemove
                            enabled: rowButton.canRemove
                            implicitWidth: 26
                            implicitHeight: 26
                            padding: 5
                            danger: true
                            iconPath: Icons.trash
                            tip: qsTr("Remove tempo point")
                            Accessible.name: qsTr("Remove tempo point at %1")
                                             .arg(rowButton.positionLabel)
                            onClicked: root.removeRow(rowButton.index)
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: tempoModel.hasRepeats
            text: qsTr("Written measures shown once; playback follows repeats.")
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            wrapMode: Text.WordWrap
        }
    }
}
