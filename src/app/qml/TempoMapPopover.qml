// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

import QtCore as Core

Sheet {
    id: root

    required property ScoreDocument document
    required property AudioController playback
    required property int currentMeasure
    property string reading: tempoModel.currentWrittenBpmText
    property string effectiveReading: tempoModel.currentEffectiveBpmText
    // Edits in the field and the fader are provisional until accepted or released.
    readonly property int proposedSpeed: speedFader.pressed ? Math.round(speedFader.value)
        : speed.acceptableInput ? Number(speed.text) : document.speed
    readonly property string proposedReading: {
        if (proposedSpeed === document.speed)
            return effectiveReading;
        let written = tempoModel.currentWrittenBpm;
        try {
            written = Number.fromLocaleString(Qt.locale(), reading);
        } catch (error) {
            // The score may not yet have a playback reading.
        }
        const rounded = Math.round(written * proposedSpeed / 10) / 10;
        return rounded.toLocaleString(Qt.locale(), "f", Number.isInteger(rounded) ? 0 : 1);
    }
    property string unitGlyph: tempoModel.currentBeatSymbol
    property bool remember: false
    property real transportHeight: 0
    property real customWidth: 720
    property bool expanded: false
    property string errorMessage: ""
    property var past: []
    property var future: []
    readonly property Item overlay: parent ? parent.Overlay.overlay : null
    readonly property real available: Math.max(1, (overlay ? overlay.width : 916) - 16)
    readonly property point origin: {
        const w = available, h = transportHeight;
        return overlay && parent ? parent.mapFromItem(overlay, 0, 0) : Qt.point(0, 0);
    }
    width: Math.min(available, expanded ? 1440 : customWidth)
    height: Math.min(implicitHeight, Math.max(1, (overlay ? overlay.height : 800) - transportHeight - 18))
    x: origin.x + 8 + (available - width) / 2
    y: origin.y + transportHeight + 8
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    Loader {
        id: settingsLoader
        active: root.remember
        sourceComponent: Core.Settings {
            category: "WrittenTempo"
            property real preferred: 720
            property bool wide: false
        }
        onLoaded: {
            root.customWidth = Math.max(520, Math.min(1440, item.preferred));
            root.expanded = item.wide;
        }
    }

    function jumpToMeasure(measureIndex: int) {
        if (measureIndex < 0 || measureIndex >= document.measureCount)
            return;
        graph.reveal(measureIndex);
        document.caretToMeasure(measureIndex);
        const seconds = document.measureStart(measureIndex);
        if (seconds >= 0)
            playback.seek(seconds);
    }
    function record(action: var) {
        past = past.slice(-63).concat([action]);
        future = [];
    }
    function edited(reply: var) {
        errorMessage = reply.ok ? "" : (reply.message ?? "");
        if (reply.changed) {
            wheelGroup.stop();
            record({ score: true });
        }
    }
    function adjust(value: real, wheel: bool) {
        const next = Math.max(25, Math.min(200, Math.round(value)));
        if (!isFinite(next) || next === document.speed)
            return;
        if (!wheel || !wheelGroup.running || !past.length || past[past.length - 1].score)
            record({ speed: document.speed });
        document.speed = next;
        if (wheel)
            wheelGroup.restart();
        else
            wheelGroup.stop();
    }
    function history(redo: bool) {
        wheelGroup.stop();
        const from = redo ? future : past;
        if (!from.length)
            return;
        const action = from[from.length - 1];
        const reverse = action.score ? action : { speed: document.speed };
        if (redo) {
            future = future.slice(0, -1);
            past = past.concat([reverse]);
        } else {
            past = past.slice(0, -1);
            future = future.concat([reverse]);
        }
        if (action.score) {
            if (redo)
                document.redo();
            else
                document.undo();
        } else {
            document.speed = action.speed;
        }
        errorMessage = "";
    }
    onOpened: graph.reveal(currentMeasure)
    onClosed: {
        if (settingsLoader.item) {
            settingsLoader.item.preferred = customWidth;
            settingsLoader.item.wide = expanded;
        }
        graph.cancel();
        points.expanded = false;
        errorMessage = "";
        past = [];
        future = [];
    }
    Timer { id: wheelGroup; interval: 450 }

    TempoMapModel {
        id: tempoModel
        objectName: "tempoMapModel"
        document: root.document
        active: root.visible
        currentMeasure: root.currentMeasure
    }

    component Reading: AbstractButton {
        id: reading

        required property string heading
        required property string bpm
        property bool written: false
        Layout.preferredWidth: 144
        Layout.minimumWidth: 0
        Layout.fillWidth: true
        Layout.maximumWidth: 144
        implicitHeight: 50
        Accessible.name: heading + " " + bpm + " BPM"
        contentItem: Column {
            spacing: 1
            PlainLabel {
                width: parent.width
                text: reading.heading
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 3
                MusicSymbol {
                    visible: reading.written
                    symbol: root.unitGlyph
                    size: 16
                    color: Theme.ink
                    anchors.verticalCenter: parent.verticalCenter
                }
                Label {
                    id: number

                    width: Math.min(54, reading.width * 0.48)
                    text: reading.bpm
                    font.pixelSize: Theme.fontTitle + 4
                    font.weight: Font.DemiBold
                    font.features: ({ "tnum": 1 })
                    horizontalAlignment: Text.AlignRight
                    fontSizeMode: Text.HorizontalFit
                    color: reading.written ? Theme.ink : Theme.accentInk
                }
                Label {
                    text: "BPM"
                    anchors.baseline: number.baseline
                    font.pixelSize: Theme.fontSmall
                    color: number.color
                }
            }
        }
    }

    component Grip: MouseArea {
        required property int direction
        property real initial
        property real down
        width: 14
        height: parent.height
        x: direction < 0 ? -root.leftPadding : parent.width
        cursorShape: Qt.SizeHorCursor
        preventStealing: true
        onPressed: mouse => {
            initial = root.width;
            down = mapToGlobal(mouse.x, mouse.y).x;
        }
        onPositionChanged: mouse => {
            if (pressed) {
                const dx = (mapToGlobal(mouse.x, mouse.y).x - down) * direction;
                root.customWidth = Math.max(520, Math.min(root.available, 1440, initial + dx * 2));
                root.expanded = false;
            }
        }
        Rectangle {
            anchors.centerIn: parent
            width: 3
            height: 35
            radius: 1.5
            color: Theme.line
        }
    }

    contentItem: FocusScope {
        implicitHeight: layout.implicitHeight
        focus: true
        Keys.onShortcutOverride: event => {
            if ((event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_Z || event.key === Qt.Key_Y)
                    || event.key === Qt.Key_Space)
                event.accepted = true;
        }
        Keys.onPressed: event => {
            if ((event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_Z || event.key === Qt.Key_Y))
                root.history(event.key === Qt.Key_Y || !!(event.modifiers & Qt.ShiftModifier));
            else if (event.key === Qt.Key_Space) {
                if (!event.isAutoRepeat)
                    root.playback.togglePlayback();
            } else
                return;
            event.accepted = true;
        }
        Flickable {
            id: page

            anchors.fill: parent
            contentHeight: layout.implicitHeight
            contentWidth: width
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            FocusFollower {
                view: page
            }
            ColumnLayout {
                id: layout

                width: parent.width
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Written tempo map")
                        font.pixelSize: Theme.fontTitle + 2
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        color: Theme.ink
                    }
                    IconButton {
                        objectName: "tempoMapUndo"
                        iconPath: Icons.undo
                        tip: qsTr("Undo")
                        enabled: root.past.length > 0
                        onClicked: root.history(false)
                    }
                    IconButton {
                        objectName: "tempoMapRedo"
                        iconPath: Icons.redo
                        tip: qsTr("Redo")
                        enabled: root.future.length > 0
                        onClicked: root.history(true)
                    }
                    IconButton {
                        objectName: "tempoMapExpand"
                        iconPath: Icons.expandWidth
                        tip: root.expanded ? qsTr("Restore width") : qsTr("Expand map")
                        checked: root.expanded
                        onClicked: root.expanded = !root.expanded
                    }
                    IconButton {
                        objectName: "tempoMapClose"
                        iconPath: Icons.close
                        tip: qsTr("Close")
                        onClicked: root.close()
                    }
                }
                TempoPlot {
                    id: graph

                    objectName: "tempoPlot"
                    Layout.fillWidth: true
                    map: tempoModel
                    playback: root.playback
                    onEdited: reply => root.edited(reply)
                    onInspect: row => points.inspect(row)
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: Theme.scaled(66)
                    radius: Theme.radiusSheet
                    color: Theme.accentWash
                    RowLayout {
                        anchors.centerIn: parent
                        width: Math.min(parent.width, Theme.scaled(604))
                        spacing: 4
                        Reading {
                            objectName: "tempoMapWritten"
                            written: true
                            heading: qsTr("Written tempo")
                            bpm: root.reading
                            onClicked: points.inspect(tempoModel.activePointIndex)
                        }
                        Label { text: "×"; color: Theme.inkSoft; font.pixelSize: Theme.fontTitle }
                        Column {
                            Layout.preferredWidth: Theme.scaled(250)
                            Layout.minimumWidth: 0
                            Layout.maximumWidth: Theme.scaled(250)
                            Layout.fillWidth: true
                            PlainLabel {
                                width: parent.width
                                horizontalAlignment: Text.AlignHCenter
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideRight
                                text: qsTr("Practice speed")
                                color: Theme.inkSoft
                            }
                            Row {
                                anchors.horizontalCenter: parent.horizontalCenter
                                spacing: 4
                                Fader {
                                    id: speedFader

                                    objectName: "tempoMapFader"
                                    width: Math.min(Theme.scaled(138), Math.max(0, parent.parent.width - Theme.scaled(122)))
                                    visible: width > 50
                                    anchors.verticalCenter: parent.verticalCenter
                                    from: 25
                                    to: 200
                                    stepSize: 1
                                    snapMode: Slider.SnapAlways
                                    tip: qsTr("Practice speed")
                                    onReleased: root.adjust(value, false)
                                    Binding {
                                        target: speedFader
                                        property: "value"
                                        value: root.document.speed
                                        when: !speedFader.pressed
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                                Field {
                                    id: speed

                                    objectName: "tempoMapSpeed"
                                    width: Theme.scaled(54)
                                    leftPadding: 4
                                    rightPadding: 4
                                    horizontalAlignment: Text.AlignHCenter
                                    font.pixelSize: Theme.fontTitle
                                    font.weight: Font.DemiBold
                                    color: Theme.accentInk
                                    selectByMouse: true
                                    onActiveFocusChanged: {
                                        if (activeFocus)
                                            selectAll();
                                        else if (!acceptableInput)
                                            commit();
                                    }
                                    validator: IntValidator { bottom: 25; top: 200 }
                                    Accessible.name: qsTr("Practice speed")
                                    background: Rectangle {
                                        color: speed.activeFocus ? Theme.surface : "transparent"
                                        border.color: speed.activeFocus ? Theme.accent : Theme.line
                                        radius: Theme.radiusSmall
                                    }
                                    text: String(speedFader.pressed ? Math.round(speedFader.value) : root.document.speed)
                                    function commit() {
                                        if (acceptableInput)
                                            root.adjust(Number(text), false);
                                        text = Qt.binding(() => String(speedFader.pressed ? Math.round(speedFader.value)
                                                                                          : root.document.speed));
                                    }
                                    onEditingFinished: commit()
                                    Keys.onEscapePressed: {
                                        text = String(root.document.speed);
                                        commit();
                                        graph.forceActiveFocus(Qt.OtherFocusReason);
                                    }
                                    onAccepted: graph.forceActiveFocus(Qt.OtherFocusReason)
                                    WheelHandler {
                                        onWheel: event => {
                                            root.adjust(root.document.speed + Math.sign(event.angleDelta.y)
                                                        * (event.modifiers & Qt.ShiftModifier ? 5 : 1), true);
                                        }
                                    }
                                }
                                Label {
                                    text: " %"
                                    color: Theme.ink
                                    anchors.verticalCenter: parent.verticalCenter
                                    IconButton {
                                        anchors.left: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: root.document.speed !== 100
                                        iconPath: Icons.undo
                                        tip: qsTr("Reset to 100 %")
                                        onClicked: root.adjust(100, false)
                                    }
                                }
                            }

                        }
                        Label { text: "="; color: Theme.inkSoft; font.pixelSize: Theme.fontTitle }
                        Reading {
                            objectName: "tempoMapEffective"
                            heading: qsTr("Playback")
                            bpm: root.proposedReading
                            enabled: false
                        }
                    }
                }
                Label {
                    objectName: "tempoMapError"
                    visible: root.errorMessage.length > 0
                    text: root.errorMessage
                    color: Theme.dangerInk
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                TempoPointList {
                    id: points

                    Layout.fillWidth: true
                    map: tempoModel
                    onJump: measure => root.jumpToMeasure(measure)
                    onEdited: reply => root.edited(reply)
                }
            }
        }
        Grip { direction: -1 }
        Grip { direction: 1 }
    }
}
