// SPDX-License-Identifier: AGPL-3.0-or-later
// Combined track volume fader with a live peak meter behind its stationary
// value thumb, a held peak marker and a clickable clip/reset badge.
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import Ghostnote.App

Item {
    id: root

    required property real stored
    required property MeterHub hub
    required property string point
    property bool active: true
    property bool example: false
    property bool stereo: point === "master" || MixerStyle.stereo
    property int design: point === "master" ? 0 : MixerStyle.meter
    property color tint: Theme.accent
    property real from: 0
    property real to: 1
    property real defaultValue: 0.8
    property real stepSize: 0.01
    property string tip
    property string popupObjectName: "trackVolumePopup"
    property string percentObjectName: "trackVolumePercent"
    property string percentAccessibleName: qsTr("Track volume (%)")
    property bool showReset: true
    readonly property real value: slider.value
    readonly property bool clipped: bars.peak >= 0
    readonly property string peakText: isFinite(bars.peak) ? qsTr("%1 dBFS").arg(bars.peak.toFixed(1)) : "–"
    readonly property string levelText: isFinite(bars.level) ? qsTr("%1 dBFS").arg(bars.level.toFixed(1)) : "–"
    readonly property string volumeSummary: root.tip.length > 0
                                          ? root.tip
                                          : qsTr("Volume %1 %").arg(Math.round(slider.value * 100))
    readonly property string meterSummary: !bars.live && !isFinite(bars.peak)
                                         ? qsTr("silent")
                                         : (root.clipped
                                            ? qsTr("level %1, peak %2, clipped").arg(root.levelText).arg(root.peakText)
                                            : qsTr("level %1, peak %2").arg(root.levelText).arg(root.peakText))

    signal preview(real volume)
    signal commit(real volume)

    function clearPeak() {
        bars.clearPeak();
    }

    function cancelGesture() {
        clickTimer.stop();
        entry.close();
        if (drag.pressed) {
            drag.canceledByKey = true;
            drag.dragged = false;
        }
    }

    function openEntry() {
        clickTimer.stop();
        entry.open();
    }

    function openMenu() {
        if (!root.example)
            menu.createObject(root, { dial: false }).popup();
    }

    function commitStep(next: real) {
        const clamped = Math.max(root.from, Math.min(root.to, next));
        if (clamped !== slider.value) {
            root.preview(clamped);
            root.commit(clamped);
        }
    }

    function resetToDefault() {
        const target = Math.max(root.from, Math.min(root.to, root.defaultValue));
        drag.shown = target;
        root.preview(target);
        root.commit(target);
    }

    implicitWidth: 120
    implicitHeight: 26

    onActiveFocusChanged: {
        if (activeFocus && !slider.activeFocus)
            slider.forceActiveFocus(Qt.TabFocusReason);
    }
    Keys.onReturnPressed: event => {
        if (!reset.activeFocus) {
            event.accepted = true;
            root.openEntry();
        }
    }
    Keys.onEnterPressed: event => {
        if (!reset.activeFocus) {
            event.accepted = true;
            root.openEntry();
        }
    }
    Keys.onPressed: event => {
        if (!reset.activeFocus && event.key === Qt.Key_F2) {
            event.accepted = true;
            root.openEntry();
        } else if (!root.example && event.key === Qt.Key_Menu) {
            event.accepted = true;
            root.openMenu();
        }
    }

    Component {
        id: menu
        MixerMenu {}
    }

    Timer {
        id: clickTimer

        interval: 220
        repeat: false
        onTriggered: {
            if (root.visible && root.enabled && !drag.pressed)
                entry.open();
        }
    }

    T.Slider {
        id: slider

        objectName: "trackMeterFaderSlider"
        x: 0
        y: 0
        width: Math.max(0, root.width - (reset.visible ? reset.width + 4 : 0))
        height: root.height
        from: root.from
        to: root.to
        stepSize: root.stepSize
        value: drag.pressed && !drag.canceledByKey ? drag.shown : root.stored
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.ignored: root.example
        opacity: root.enabled ? 1.0 : 0.38
        Accessible.name: qsTr("%1, %2").arg(root.volumeSummary).arg(root.meterSummary)

        // Keyboard steps commit one step at a time (ADR-0235).
        onMoved: {
            root.preview(value);
            if (!pressed)
                root.commit(value);
        }
        onPressedChanged: {
            if (!pressed)
                root.commit(value);
        }
        Keys.onReturnPressed: event => {
            event.accepted = true;
            root.openEntry();
        }
        Keys.onEnterPressed: event => {
            event.accepted = true;
            root.openEntry();
        }
        Keys.onEscapePressed: event => {
            if (drag.pressed) {
                drag.cancelDrag();
                event.accepted = true;
            } else {
                event.accepted = false;
            }
        }
        Keys.onPressed: event => {
            if (event.key === Qt.Key_F2) {
                event.accepted = true;
                root.openEntry();
            } else if (event.key === Qt.Key_Up) {
                event.accepted = true;
                root.commitStep(slider.value + root.stepSize);
            } else if (event.key === Qt.Key_Down) {
                event.accepted = true;
                root.commitStep(slider.value - root.stepSize);
            } else if (event.key === Qt.Key_PageUp) {
                event.accepted = true;
                root.commitStep(slider.value + root.stepSize * 10);
            } else if (event.key === Qt.Key_PageDown) {
                event.accepted = true;
                root.commitStep(slider.value - root.stepSize * 10);
            } else if (!root.example && event.key === Qt.Key_Menu) {
                event.accepted = true;
                root.openMenu();
            }
        }

        TapHandler {
            enabled: !root.example
            acceptedButtons: Qt.RightButton
            onTapped: root.openMenu()
        }

        ToolTip.visible: !entry.visible && (drag.pressed || slider.hovered || slider.visualFocus)
        ToolTip.delay: drag.pressed ? 0 : Theme.tipDelay
        ToolTip.text: root.volumeSummary

        background: Item {
            x: slider.leftPadding
            y: slider.topPadding
            width: slider.availableWidth
            height: slider.availableHeight

            Rectangle {
                id: frame

                x: 0
                y: Math.round((parent.height - height) / 2)
                width: parent.width
                height: Math.max(12, parent.height - 4)
                radius: 3
                color: Theme.bar
                border.width: slider.visualFocus ? 2 : 1
                border.color: slider.visualFocus ? Theme.accentInk : Theme.line

                TrackPeak {
                    id: bars

                    objectName: "trackMeterFaderPeak"
                    x: 2
                    y: 2
                    width: Math.max(0, parent.width - 4)
                    height: Math.max(6, parent.height - 8)
                    stereo: root.stereo
                    dots: root.design === 1
                    opacity: dots ? 0 : 1
                    Component.onCompleted: {
                        if (root.example)
                            preview();
                    }
                    hub: root.hub
                    point: root.point
                    active: root.active
                    track: Theme.faint
                    colour: Theme.success
                    warning: Theme.solo
                    hot: Theme.danger
                    marker: root.clipped ? Theme.dangerInk : Theme.ink
                }

                Loader {
                    active: bars.dots
                    x: bars.x
                    y: bars.y
                    width: bars.width
                    height: bars.height
                    sourceComponent: Item {
                        Repeater {
                            model: root.stereo ? 2 : 1
                            delegate: Item {
                                id: strip

                                required property int index
                                width: parent.width
                                height: root.stereo ? parent.height / 2 : parent.height
                                y: index * height
                                readonly property real level: !root.stereo ? Math.max(bars.leftLevel, bars.rightLevel)
                                                                         : index ? bars.rightLevel : bars.leftLevel
                                readonly property real peak: !root.stereo ? Math.max(bars.heldLeft, bars.heldRight)
                                                                        : index ? bars.heldRight : bars.heldLeft
                                readonly property int count: Math.max(4, Math.floor(width / 6))
                                Repeater {
                                    model: strip.count
                                    Rectangle {
                                        required property int index
                                        readonly property real db: -60 + 66 * (index + 0.5) / strip.count
                                        width: root.stereo ? 4 : 5
                                        height: width
                                        radius: width / 2
                                        y: (parent.height - height) / 2
                                        x: index * (parent.width - width) / (strip.count - 1)
                                        color: index === Math.min(strip.count - 1, Math.floor((strip.peak + 60) * strip.count / 66))
                                               ? bars.marker : db > strip.level ? bars.track
                                               : db >= 0 ? bars.hot : db >= -6 ? bars.warning : bars.colour
                                    }
                                }
                            }
                        }
                    }
                }

                // Separate stationary value rail so the set volume span remains
                // legible by position and geometry even when loud signal fills behind it.
                Rectangle {
                    id: valueRail

                    x: 2
                    y: parent.height - 5
                    width: Math.max(0, parent.width - 4)
                    height: 3
                    radius: 1.5
                    color: Theme.faint

                    Rectangle {
                        width: Math.max(0, Math.min(parent.width, slider.visualPosition * parent.width))
                        height: parent.height
                        radius: parent.radius
                        color: root.tint
                    }
                }
            }
        }

        // Protruding haloed thumb with centre notch: readable against any meter
        // colour without relying on hue.
        handle: Rectangle {
            id: thumb

            objectName: "trackMeterFaderThumb"
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + (slider.availableHeight - height) / 2
            width: 10
            height: Math.min(28, Math.max(14, slider.height))
            radius: 3
            color: Theme.ink
            border.color: Theme.surface
            border.width: 2

            Rectangle {
                width: 2
                height: Math.max(4, parent.height - 8)
                anchors.centerIn: parent
                radius: 1
                color: Theme.surface
            }
        }

        MouseArea {
            id: drag

            property real shown: root.stored
            property real origin: root.stored
            property real start: 0
            property bool dragged: false
            property bool justReset: false
            property bool canceledByKey: false

            function cancelDrag() {
                canceledByKey = true;
                dragged = false;
                shown = origin;
                clickTimer.stop();
                root.preview(origin);
            }

            anchors.fill: parent
            cursorShape: Qt.SizeHorCursor
            onPressed: mouse => {
                clickTimer.stop();
                slider.forceActiveFocus(Qt.MouseFocusReason);
                origin = root.stored;
                shown = origin;
                start = mouse.x;
                dragged = false;
                justReset = false;
                canceledByKey = false;
            }
            onPositionChanged: mouse => {
                if (!pressed || canceledByKey || (!dragged && Math.abs(mouse.x - start) < 2))
                    return;
                dragged = true;
                const pos = (mouse.x - slider.handle.width / 2) / Math.max(1, width - slider.handle.width);
                shown = slider.valueAt(Math.max(0, Math.min(1, pos)));
                root.preview(shown);
            }
            onDoubleClicked: {
                clickTimer.stop();
                entry.close();
                dragged = false;
                justReset = true;
                root.resetToDefault();
            }
            onReleased: {
                if (canceledByKey) {
                    canceledByKey = false;
                    return;
                }
                if (justReset) {
                    justReset = false;
                    return;
                }
                if (dragged)
                    root.commit(shown);
                else
                    clickTimer.restart();
            }
            onCanceled: {
                clickTimer.stop();
                dragged = false;
                shown = origin;
                if (!canceledByKey)
                    root.preview(origin);
            }
        }

        Popup {
            id: entry

            objectName: root.popupObjectName
            x: parent.width >= width ? (parent.width - width) * slider.position : 0
            y: -height
            margins: 4
            padding: 2
            focus: true
            onOpened: {
                amount.text = Math.round(slider.value * 100).toString();
                amount.forceActiveFocus();
                amount.selectAll();
            }
            background: Rectangle {
                color: Theme.surface
                radius: Theme.radiusSmall
                border.color: root.tint
            }
            contentItem: Field {
                id: amount

                objectName: root.percentObjectName
                implicitWidth: Theme.scaled(78)
                maximumLength: 3
                validator: IntValidator { bottom: 0; top: 100 }
                Accessible.name: root.percentAccessibleName
                onAccepted: {
                    const trimmed = text.trim();
                    if (trimmed.length > 0) {
                        const parsed = Number.fromLocaleString(Qt.locale(), trimmed);
                        if (isFinite(parsed))
                            root.commit(Math.max(root.from, Math.min(root.to, parsed / 100)));
                    }
                    entry.close();
                }
                Keys.onEscapePressed: entry.close()
                PlainLabel {
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: "%"
                    color: Theme.inkSoft
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }

    AbstractButton {
        id: reset

        objectName: "trackMeterFaderReset"
        visible: root.showReset
        Accessible.ignored: root.example
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: 16
        height: Math.max(20, root.height - 2)
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Accessible.name: root.clipped
                         ? qsTr("Clipped at %1, reset peak").arg(root.peakText)
                         : qsTr("Reset peak %1").arg(root.peakText)
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: qsTr("Level %1, peak %2").arg(root.levelText).arg(root.peakText) + "\n" + Accessible.name
        onClicked: root.clearPeak()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: 3
            color: root.clipped ? Theme.danger : Theme.faint
            border.width: root.clipped ? 2 : (reset.visualFocus || reset.hovered ? 1 : 0)
            border.color: root.clipped ? Theme.dangerInk : (reset.visualFocus ? Theme.accentInk : Theme.ink)
        }
        contentItem: PlainLabel {
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: root.clipped ? "!" : (root.hub && root.hub.running && !bars.live ? "–" : "")
            color: root.clipped ? Theme.tintText : Theme.ink
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
    }
}
